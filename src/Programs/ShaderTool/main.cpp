/// @file
/// lattice_shader_tool (ADR-0018, section 4): reads a .dxil compiled by DXC, finds the resources
/// it reads and their names by reflection, and writes the .shader container that loadShader reads.
///
///     lattice_shader_tool --dxc-dir <folder of dxc.exe> --stage vs|ps|cs
///                         --input <file.dxil> --output <file.shader> [--source <file.hlsl>]
///                         [--kind shader|surface]
///                         [--spirv <file.spv> --spirv-output <file.shader>]
///
/// With --spirv, it also writes the .shader of Vulkan, with the bindings found in the .dxil, and checks that
/// the SPIR-V has the same ones (ADR-0027, section 6).
///
/// It also checks that the inputs of a vertex shader are numbered in their order (ADR-0027, section 3).
///
/// --source only changes the messages: they name the .hlsl file, which the user edits, rather
/// than the intermediate .dxil. --kind surface also checks that the shader leaves the slots of the
/// engine alone (ADR-0021, section 5).
///
/// It runs inside the build: errors go to stderr as "<file>: error: <message>", which Visual
/// Studio shows in its error list, and the exit code 1 fails the build.

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <wrl/client.h>

#include <d3d12shader.h>
#include <dxcapi.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "RHI/Pipeline.h"
#include "RHI/Shader.h"
#include "RHI/ShaderFile.h"
#include "ShaderTool/Spirv.h"

namespace {
	using lattice::rhi::ShaderBinding;
	using lattice::rhi::ShaderBindingKind;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderFormat;
	using lattice::rhi::ShaderMember;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::ShaderValueType;
	using lattice::rhi::maxSlots;
	using lattice::rhi::registerLetter;
	using lattice::shadertool::SpirvResource;
	using lattice::shadertool::findBindingError;
	using lattice::shadertool::readSpirvResources;
	using Microsoft::WRL::ComPtr;

	/// What the command line asks for.
	struct ToolOptions {
		std::filesystem::path dxcDir;	///< where dxcompiler.dll is: next to dxc.exe
		std::filesystem::path input;	///< the .dxil written by DXC
		std::filesystem::path output;	///< the .shader to write
		std::filesystem::path source;	///< optional: the .hlsl file, named in the messages
		std::filesystem::path spirv;		///< optional: the .spv of the same shader, written by the DXC of Vulkan
		std::filesystem::path spirvOutput;	///< with spirv: the .shader of Vulkan to write
		ShaderStage stage{ShaderStage::Vertex};
		bool isSurface = false;			///< a surface shader, between the two files of the engine
	};

	void printUsage()
	{
		std::fputs("usage: lattice_shader_tool --dxc-dir <folder> --stage vs|ps|cs --input <file.dxil> --output <file.shader> [--source <file.hlsl>] [--kind shader|surface] [--spirv <file.spv> --spirv-output <file.shader>]\n", stderr);
	}

	/// "vs", "ps" or "cs", as in shader file names (ADR-0017, section 4).
	std::optional<ShaderStage> parseStage(std::string_view text)
	{
		if (text == "vs") return ShaderStage::Vertex;
		if (text == "ps") return ShaderStage::Pixel;
		if (text == "cs") return ShaderStage::Compute;
		return std::nullopt;
	}

	/// Reads the "--name value" pairs. Prints the problem and the usage, and returns nothing, if an
	/// option is unknown, has no value, or is missing.
	std::optional<ToolOptions> parseArguments(int argc, char** argv)
	{
		ToolOptions options;
		bool hasDxcDir = false, hasStage = false, hasInput = false, hasOutput = false;

		for (int i = 1; i < argc; i += 2) {
			const std::string_view name = argv[i];
			if (i + 1 >= argc) {
				std::fprintf(stderr, "lattice_shader_tool: error: option %s has no value\n", argv[i]);
				printUsage();
				return std::nullopt;
			}
			const std::string_view value = argv[i + 1];

			if (name == "--dxc-dir") {
				options.dxcDir = value;
				hasDxcDir = true;
			}
			else if (name == "--stage") {
				const std::optional<ShaderStage> stage = parseStage(value);
				if (!stage) {
					std::fprintf(stderr, "lattice_shader_tool: error: unknown stage %s, expected vs, ps or cs\n", argv[i + 1]);
					return std::nullopt;
				}
				options.stage = *stage;
				hasStage = true;
			}
			else if (name == "--input") {
				options.input = value;
				hasInput = true;
			}
			else if (name == "--output") {
				options.output = value;
				hasOutput = true;
			}
			else if (name == "--source") {
				options.source = value;
			}
			else if (name == "--spirv") {
				options.spirv = value;
			}
			else if (name == "--spirv-output") {
				options.spirvOutput = value;
			}
			else if (name == "--kind") {
				if (value != "shader" && value != "surface") {
					std::fprintf(stderr, "lattice_shader_tool: error: unknown kind %s, expected shader or surface\n", argv[i + 1]);
					return std::nullopt;
				}
				options.isSurface = value == "surface";
			}
			else {
				std::fprintf(stderr, "lattice_shader_tool: error: unknown option %s\n", argv[i]);
				printUsage();
				return std::nullopt;
			}
		}

		if (!hasDxcDir || !hasStage || !hasInput || !hasOutput) {
			std::fputs("lattice_shader_tool: error: --dxc-dir, --stage, --input and --output are all required\n", stderr);
			printUsage();
			return std::nullopt;
		}
		if (options.spirv.empty() != options.spirvOutput.empty()) {
			std::fputs("lattice_shader_tool: error: --spirv and --spirv-output go together\n", stderr);
			printUsage();
			return std::nullopt;
		}
		return options;
	}

	/// Prints "<file>: error: <message>", the form Visual Studio puts in its error list.
	void printError(const std::filesystem::path& file, const char* message)
	{
		std::fprintf(stderr, "%s: error: %s\n", file.string().c_str(), message);
	}

	/// The same, with the failed HRESULT.
	void printError(const std::filesystem::path& file, const char* message, HRESULT hr)
	{
		std::fprintf(stderr, "%s: error: %s (HRESULT 0x%08X)\n", file.string().c_str(), message, static_cast<unsigned>(hr));
	}

	/// The whole file, or nothing if it cannot be opened or read.
	std::optional<std::vector<std::byte>> readFile(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		if (!file) {
			return std::nullopt;
		}
		const std::streamsize size = file.tellg();
		if (size < 0) {
			return std::nullopt;
		}
		std::vector<std::byte> bytes(static_cast<std::size_t>(size));
		file.seekg(0);
		if (!file.read(reinterpret_cast<char*>(bytes.data()), size)) {
			return std::nullopt;
		}
		return bytes;
	}

	/// Loads dxcompiler.dll from dxcDir and creates DXC's utility object. The DLL is never
	/// unloaded: the COM objects it creates run its code until they are destroyed, and the process
	/// ends soon after. Returns null, after printing why, on failure.
	ComPtr<IDxcUtils> loadDxcUtils(const std::filesystem::path& dxcDir)
	{
		const std::filesystem::path dllPath = dxcDir / "dxcompiler.dll";
		const HMODULE module = LoadLibraryW(dllPath.c_str());
		if (!module) {
			printError(dllPath, "could not load the DXC library", HRESULT_FROM_WIN32(GetLastError()));
			return nullptr;
		}

		const auto createInstance = reinterpret_cast<DxcCreateInstanceProc>(GetProcAddress(module, "DxcCreateInstance"));
		if (!createInstance) {
			printError(dllPath, "has no DxcCreateInstance function");
			return nullptr;
		}

		ComPtr<IDxcUtils> utils;
		const HRESULT hr = createInstance(CLSID_DxcUtils, IID_PPV_ARGS(&utils));
		if (FAILED(hr)) {
			printError(dllPath, "could not create IDxcUtils", hr);
			return nullptr;
		}
		return utils;
	}

	/// The reflection of a DXIL container: what the shader reads. Null on failure; the caller
	/// prints the error, with the shader's path.
	ComPtr<ID3D12ShaderReflection> reflect(IDxcUtils* utils, std::span<const std::byte> dxil, HRESULT& hr)
	{
		const DxcBuffer buffer{
			.Ptr = dxil.data(),
			.Size = dxil.size(),
			.Encoding = 0,	// bytecode, not text
		};
		ComPtr<ID3D12ShaderReflection> reflection;
		hr = utils->CreateReflection(&buffer, IID_PPV_ARGS(&reflection));
		if (FAILED(hr)) {
			return nullptr;
		}
		return reflection;
	}

	/// What the names of the engine's own resources start with.
	constexpr std::string_view kEnginePrefix = "Lattice";

	/// The kind of binding of a resource, or nothing for one the engine cannot bind: raw and typed
	/// buffers, buffers with a counter, volumes, texture arrays that are only read, textures of signed
	/// integers, comparison samplers (ADR-0020, section 8; ADR-0022, sections 2 and 3).
	std::optional<ShaderBindingKind> bindingKind(const D3D12_SHADER_INPUT_BIND_DESC& bind)
	{
		switch (bind.Type) {
		case D3D_SIT_CBUFFER:
			return ShaderBindingKind::ConstantBuffer;
		case D3D_SIT_TEXTURE:
			// Buffer<float4>, Texture3D and the others have this type too.
			if (bind.Dimension == D3D_SRV_DIMENSION_TEXTURE2D
				&& bind.ReturnType != D3D_RETURN_TYPE_SINT) {	// uint: Format::R32Uint
				return ShaderBindingKind::Texture;
			}
			// A cube is read through a sampler, which cannot read integers.
			if (bind.Dimension == D3D_SRV_DIMENSION_TEXTURECUBE
				&& bind.ReturnType != D3D_RETURN_TYPE_SINT && bind.ReturnType != D3D_RETURN_TYPE_UINT) {
				return ShaderBindingKind::TextureCube;
			}
			return std::nullopt;
		case D3D_SIT_SAMPLER:
			if ((bind.uFlags & D3D_SIF_COMPARISON_SAMPLER) == 0) {
				return ShaderBindingKind::Sampler;
			}
			return std::nullopt;
		case D3D_SIT_STRUCTURED:
			return ShaderBindingKind::Buffer;
		case D3D_SIT_UAV_RWSTRUCTURED:
			return ShaderBindingKind::StorageBuffer;
		case D3D_SIT_UAV_RWTYPED:
			// RWBuffer and RWTexture3D have this type too. Integers are allowed.
			if (bind.Dimension == D3D_SRV_DIMENSION_TEXTURE2D) {
				return ShaderBindingKind::StorageTexture;
			}
			if (bind.Dimension == D3D_SRV_DIMENSION_TEXTURE2DARRAY) {	// the faces of a cube
				return ShaderBindingKind::StorageTextureArray;
			}
			return std::nullopt;
		default:
			return std::nullopt;
		}
	}

	/// The constant buffer that holds the values of a material: each one is set by its name, so only
	/// the types a material can set are allowed in it (ADR-0021, section 6).
	constexpr std::string_view kMaterialBuffer = "Material";

	/// The type of a member of a constant buffer: float to float4, or Other.
	ShaderValueType valueType(const D3D12_SHADER_TYPE_DESC& type)
	{
		const bool isFloats = type.Type == D3D_SVT_FLOAT && type.Elements == 0	// 0: not an array
			&& (type.Class == D3D_SVC_SCALAR || type.Class == D3D_SVC_VECTOR);
		if (!isFloats) {
			return ShaderValueType::Other;
		}
		switch (type.Columns) {
		case 1: return ShaderValueType::Float;
		case 2: return ShaderValueType::Float2;
		case 3: return ShaderValueType::Float3;
		case 4: return ShaderValueType::Float4;
		default: return ShaderValueType::Other;
		}
	}

	/// Fills the size and the members of a constant buffer. Prints an error and returns false if the
	/// reflection cannot be read, or for a type a material cannot set.
	bool collectMembers(ID3D12ShaderReflection* reflection, ShaderBinding& binding, const std::filesystem::path& input)
	{
		char message[256];

		// Owned by the reflection, like the variables and types below: not COM references to release.
		ID3D12ShaderReflectionConstantBuffer* buffer = reflection->GetConstantBufferByName(binding.name.c_str());
		D3D12_SHADER_BUFFER_DESC bufferDesc{};
		HRESULT hr = buffer->GetDesc(&bufferDesc);
		if (FAILED(hr)) {
			std::snprintf(message, sizeof(message), "could not read the size of %s", binding.name.c_str());
			printError(input, message, hr);
			return false;
		}
		binding.size = bufferDesc.Size;

		for (UINT i = 0; i < bufferDesc.Variables; ++i) {
			ID3D12ShaderReflectionVariable* variable = buffer->GetVariableByIndex(i);
			D3D12_SHADER_VARIABLE_DESC variableDesc{};
			D3D12_SHADER_TYPE_DESC typeDesc{};
			hr = variable->GetDesc(&variableDesc);
			if (SUCCEEDED(hr)) {
				hr = variable->GetType()->GetDesc(&typeDesc);
			}
			if (FAILED(hr)) {
				std::snprintf(message, sizeof(message), "could not read member %u of %s", i, binding.name.c_str());
				printError(input, message, hr);
				return false;
			}

			const ShaderValueType type = valueType(typeDesc);
			if (type == ShaderValueType::Other && binding.name == kMaterialBuffer) {
				std::snprintf(message, sizeof(message),
					"%s, in cbuffer Material, must be a float, float2, float3 or float4 (ADR-0021)", variableDesc.Name);
				printError(input, message);
				return false;
			}
			binding.members.push_back(ShaderMember{variableDesc.Name, type, variableDesc.StartOffset});
		}
		return true;
	}

	/// The bytes a type takes in a StructuredBuffer, and what its position must be a multiple of on Vulkan
	/// and OpenGL (std430).
	struct TypeLayout {
		std::uint32_t size = 0;
		std::uint32_t alignment = 1;
	};

	/// The layout of a type used by a buffer, if it is the same on every API; if not, prints why and
	/// returns nothing (ADR-0022, section 2). D3D12 packs the members, std430 aligns them: nothing may
	/// have to move.
	/// @param path What the messages name: "items", then "items.position" for its members.
	std::optional<TypeLayout> commonLayout(ID3D12ShaderReflectionType* type, const std::string& path, const std::filesystem::path& input)
	{
		const auto refuse = [&](const std::string& reason) {
			printError(input, (path + " " + reason + " (ADR-0022)").c_str());
			return std::nullopt;
		};

		D3D12_SHADER_TYPE_DESC desc{};
		const HRESULT hr = type->GetDesc(&desc);
		if (FAILED(hr)) {
			printError(input, ("could not read the type of " + path).c_str(), hr);
			return std::nullopt;
		}

		TypeLayout layout;
		// The layout of count values in a row: an array, or the vectors of a matrix.
		const auto repeat = [&](std::uint32_t count, const char* what) {
			if (layout.size % layout.alignment != 0) {
				refuse("is " + std::string(what) + " " + std::to_string(layout.size) + " bytes, Vulkan and OpenGL need a multiple of "
					+ std::to_string(layout.alignment) + ": use 4 components or add a reserved member");
				return false;
			}
			layout.size *= count;
			return true;
		};

		if (desc.Class == D3D_SVC_STRUCT) {	// Rows and Columns mean nothing here
			for (UINT i = 0; i < desc.Members; ++i) {
				ID3D12ShaderReflectionType* memberType = type->GetMemberTypeByIndex(i);
				const std::string memberPath = path + "." + type->GetMemberTypeName(i);
				const std::optional<TypeLayout> member = commonLayout(memberType, memberPath, input);
				D3D12_SHADER_TYPE_DESC memberDesc{};
				if (!member || FAILED(memberType->GetDesc(&memberDesc))) {
					return std::nullopt;
				}
				// Relative to its struct, which is itself at a multiple of a larger alignment.
				if (memberDesc.Offset % member->alignment != 0) {
					printError(input, (memberPath + " starts at byte " + std::to_string(memberDesc.Offset) + ", Vulkan and OpenGL need a multiple of "
						+ std::to_string(member->alignment) + ": reorder the members or add a reserved one (ADR-0022)").c_str());
					return std::nullopt;
				}
				layout.size = memberDesc.Offset + member->size;
				layout.alignment = std::max(layout.alignment, member->alignment);
			}
			if (layout.size % layout.alignment != 0) {
				return refuse("is a struct of " + std::to_string(layout.size) + " bytes, Vulkan and OpenGL need a multiple of "
					+ std::to_string(layout.alignment) + ": add reserved members at its end");
			}
		}
		else {
			if (desc.Type != D3D_SVT_FLOAT && desc.Type != D3D_SVT_INT && desc.Type != D3D_SVT_UINT && desc.Type != D3D_SVT_BOOL) {
				return refuse("has a type the engine does not use in buffers: only float, int, uint and bool");
			}
			const bool isMatrix = desc.Class == D3D_SVC_MATRIX_COLUMNS || desc.Class == D3D_SVC_MATRIX_ROWS;
			// A matrix is stored as its columns, each with one value per row; or the other way round.
			const bool isByColumns = desc.Class == D3D_SVC_MATRIX_COLUMNS;
			const std::uint32_t components = isByColumns ? desc.Rows : desc.Columns;
			layout.size = components * 4;
			layout.alignment = (components == 3 ? 4 : components) * 4;
			if (isMatrix && !repeat(isByColumns ? desc.Columns : desc.Rows, "a matrix of vectors of")) {
				return std::nullopt;
			}
		}

		if (desc.Elements > 0 && !repeat(desc.Elements, "an array of elements of")) {	// 0: not an array
			return std::nullopt;
		}
		return layout;
	}

	/// Whether the elements of a buffer have the same bytes on every API. Prints an error if not.
	bool checkElementLayout(ID3D12ShaderReflection* reflection, const char* name, const std::filesystem::path& input)
	{
		// Owned by the reflection. It describes the element of a buffer as the only variable of a cbuffer.
		ID3D12ShaderReflectionType* type = reflection->GetConstantBufferByName(name)->GetVariableByIndex(0)->GetType();
		const std::optional<TypeLayout> layout = commonLayout(type, name, input);
		if (!layout) {
			return false;
		}
		// The elements follow each other, like in an array: a StructuredBuffer<float3> fails here.
		if (layout->size % layout->alignment != 0) {
			printError(input, (std::string(name) + " has elements of " + std::to_string(layout->size) + " bytes, Vulkan and OpenGL need a multiple of "
				+ std::to_string(layout->alignment) + ": use 4 components (ADR-0022)").c_str());
			return false;
		}
		return true;
	}

	/// The resources the shader reads, as bindings. Prints an error naming the resource, and returns
	/// nothing, for anything the engine cannot bind (ADR-0018, section 4; ADR-0020, section 8;
	/// ADR-0022, section 4).
	std::optional<std::vector<ShaderBinding>> collectBindings(ID3D12ShaderReflection* reflection, ShaderStage stage, bool isSurface, const std::filesystem::path& input)
	{
		D3D12_SHADER_DESC desc{};
		HRESULT hr = reflection->GetDesc(&desc);
		if (FAILED(hr)) {
			printError(input, "could not read the shader description", hr);
			return std::nullopt;
		}

		std::vector<ShaderBinding> bindings;
		bindings.reserve(desc.BoundResources);
		char message[256];

		for (UINT i = 0; i < desc.BoundResources; ++i) {
			D3D12_SHADER_INPUT_BIND_DESC bind{};
			hr = reflection->GetResourceBindingDesc(i, &bind);
			if (FAILED(hr)) {
				printError(input, "could not read a resource binding", hr);
				return std::nullopt;
			}

			const std::optional<ShaderBindingKind> kind = bindingKind(bind);
			if (!kind) {
				std::snprintf(message, sizeof(message),
					"uses %s: the engine binds only cbuffer, Texture2D of floats or uint, TextureCube of floats, SamplerState, "
					"StructuredBuffer, RWStructuredBuffer without a counter, RWTexture2D and RWTexture2DArray (ADR-0025)", bind.Name);
				printError(input, message);
				return std::nullopt;
			}
			if (bind.Space != 0) {
				std::snprintf(message, sizeof(message), "%s is in register space %u: only space 0 is used", bind.Name, bind.Space);
				printError(input, message);
				return std::nullopt;
			}
			if (bind.BindCount != 1) {
				std::snprintf(message, sizeof(message), "%s is an array of resources: not supported", bind.Name);
				printError(input, message);
				return std::nullopt;
			}
			if (bind.BindPoint >= maxSlots(*kind)) {
				const char letter = registerLetter(*kind);
				std::snprintf(message, sizeof(message), "%s uses %c%u, the last slot is %c%u",
					bind.Name, letter, bind.BindPoint, letter, maxSlots(*kind) - 1);
				printError(input, message);
				return std::nullopt;
			}

			const bool isStorage = *kind == ShaderBindingKind::StorageBuffer || *kind == ShaderBindingKind::StorageTexture
				|| *kind == ShaderBindingKind::StorageTextureArray;
			if (isStorage && stage != ShaderStage::Compute) {
				std::snprintf(message, sizeof(message), "%s uses u%u: only a compute shader can write to a resource (ADR-0022)",
					bind.Name, bind.BindPoint);
				printError(input, message);
				return std::nullopt;
			}

			// The textures of a material are images: checkSurfaceSlots would not see the difference.
			if (isSurface && *kind == ShaderBindingKind::Texture && bind.ReturnType == D3D_RETURN_TYPE_UINT
				&& !std::string_view(bind.Name).starts_with(kEnginePrefix)) {
				std::snprintf(message, sizeof(message), "%s is a texture of integers: a surface reads only textures of floats (ADR-0022)", bind.Name);
				printError(input, message);
				return std::nullopt;
			}

			ShaderBinding binding{*kind, static_cast<std::uint8_t>(bind.BindPoint), 0, bind.Name, {}};
			// For these two, DXC gives the bytes of one element in NumSamples. For a texture, it is -1.
			if (*kind == ShaderBindingKind::Buffer || *kind == ShaderBindingKind::StorageBuffer) {
				binding.size = bind.NumSamples;
				if (!checkElementLayout(reflection, bind.Name, input)) {
					return std::nullopt;
				}
			}
			if (*kind == ShaderBindingKind::ConstantBuffer && !collectMembers(reflection, binding, input)) {
				return std::nullopt;
			}
			bindings.push_back(std::move(binding));
		}
		return bindings;
	}

	/// The slots of a surface (ADR-0021, section 5). The same numbers as in
	/// Renderer/SurfaceConstants.h: the tool is built before the Renderer and does not depend on it.
	constexpr std::uint32_t kSurfaceConstantSlot = 3;
	constexpr std::uint32_t kSurfaceTextureSlots = 8;
	constexpr std::uint32_t kSurfaceSamplerSlots = 4;

	/// Whether a surface shader only reads its own slots, and no buffer nor cube, the engine's resources aside. Prints an
	/// error naming the resource if not.
	bool checkSurfaceSlots(const std::vector<ShaderBinding>& bindings, const std::filesystem::path& input)
	{
		char message[256];
		for (const ShaderBinding& binding : bindings) {
			const bool isEngine = binding.name.starts_with(kEnginePrefix);
			if ((binding.kind == ShaderBindingKind::Buffer || binding.kind == ShaderBindingKind::TextureCube) && !isEngine) {
				std::snprintf(message, sizeof(message),
					"%s is a %s: a surface has only a cbuffer Material, Texture2D and SamplerState (ADR-0022)", binding.name.c_str(),
					binding.kind == ShaderBindingKind::Buffer ? "StructuredBuffer" : "TextureCube");
				printError(input, message);
				return false;
			}

			bool isSurfaceSlot = false;
			switch (binding.kind) {
			case ShaderBindingKind::ConstantBuffer: isSurfaceSlot = binding.slot == kSurfaceConstantSlot; break;
			case ShaderBindingKind::Texture:        isSurfaceSlot = binding.slot < kSurfaceTextureSlots; break;
			case ShaderBindingKind::Sampler:        isSurfaceSlot = binding.slot < kSurfaceSamplerSlots; break;
			// A surface is a pixel shader: collectBindings already refused the last three.
			case ShaderBindingKind::Buffer:
			case ShaderBindingKind::TextureCube:
			case ShaderBindingKind::StorageBuffer:
			case ShaderBindingKind::StorageTexture:
			case ShaderBindingKind::StorageTextureArray: break;
			}

			if (!isSurfaceSlot && !isEngine) {
				std::snprintf(message, sizeof(message),
					"%s uses %c%u, kept for the engine: a surface has b3, t0 to t7 and s0 to s3 (ADR-0021)",
					binding.name.c_str(), registerLetter(binding.kind), static_cast<unsigned>(binding.slot));
				printError(input, message);
				return false;
			}
			// Its values are set by name, and checked, only under this name.
			if (isSurfaceSlot && binding.kind == ShaderBindingKind::ConstantBuffer && binding.name != kMaterialBuffer) {
				std::snprintf(message, sizeof(message),
					"%s uses b3: the cbuffer of a surface must be named Material (ADR-0021)", binding.name.c_str());
				printError(input, message);
				return false;
			}
		}
		return true;
	}

	/// Whether the inputs of a vertex shader are ATTRIBUTE0, 1, 2... in this order, what the GPU makes itself
	/// (SV_VertexID) aside. D3D12 finds them by their number, and DXC numbers them for Vulkan in the order they
	/// are written: this way both are the same (ADR-0027, section 3). Prints an error naming the input if not.
	bool checkVertexInputs(ID3D12ShaderReflection* reflection, const std::filesystem::path& input)
	{
		D3D12_SHADER_DESC desc{};
		HRESULT hr = reflection->GetDesc(&desc);
		if (FAILED(hr)) {
			printError(input, "could not read the shader description", hr);
			return false;
		}

		UINT expected = 0;
		for (UINT i = 0; i < desc.InputParameters; ++i) {
			D3D12_SIGNATURE_PARAMETER_DESC parameter{};
			hr = reflection->GetInputParameterDesc(i, &parameter);
			if (FAILED(hr)) {
				printError(input, "could not read an input of the vertex shader", hr);
				return false;
			}
			if (parameter.SystemValueType != D3D_NAME_UNDEFINED) {
				continue;
			}

			// HLSL does not tell capitals apart in semantics.
			const bool isAttribute = _stricmp(parameter.SemanticName, "ATTRIBUTE") == 0;
			if (!isAttribute || parameter.SemanticIndex != expected) {
				const std::string number = isAttribute || parameter.SemanticIndex != 0 ? std::to_string(parameter.SemanticIndex) : std::string();
				printError(input, ("reads " + std::string(parameter.SemanticName) + number + " where ATTRIBUTE" + std::to_string(expected)
					+ " is expected: the inputs of a vertex shader are ATTRIBUTE0, ATTRIBUTE1, ATTRIBUTE2... in this order (ADR-0027)").c_str());
				return false;
			}
			if (expected >= lattice::rhi::kMaxVertexAttributes) {
				printError(input, ("reads ATTRIBUTE" + std::to_string(expected) + ", the last one is ATTRIBUTE"
					+ std::to_string(lattice::rhi::kMaxVertexAttributes - 1) + " (ADR-0027)").c_str());
				return false;
			}
			++expected;
		}
		return true;
	}

	/// Writes the bytes to the file, replacing it. Returns whether it worked.
	bool writeFile(const std::filesystem::path& path, std::span<const std::byte> bytes)
	{
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		if (!file) {
			return false;
		}
		file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		return static_cast<bool>(file);
	}

	/// Writes the .shader file of a backend. Prints an error, leaves no file and returns false if it cannot.
	bool writeShaderFile(const std::filesystem::path& output, const ShaderBytecode& shader, ShaderFormat format)
	{
		const std::vector<std::byte> file = lattice::rhi::encodeShaderFile(shader, format);
		if (!writeFile(output, file)) {
			printError(output, "could not write the shader file");
			std::error_code ignored;
			std::filesystem::remove(output, ignored);
			return false;
		}
		return true;
	}

	/// The bytes of the SPIR-V of a shader, once sure that it reads the same resources as its DXIL, whose bindings
	/// are given. Prints an error and returns nothing otherwise. shown is the file named when the shader is wrong.
	std::optional<std::vector<std::byte>> readCheckedSpirv(const std::filesystem::path& spirv, std::span<const ShaderBinding> bindings, const std::filesystem::path& shown)
	{
		std::optional<std::vector<std::byte>> code = readFile(spirv);
		if (!code) {
			printError(spirv, "could not read the compiled shader");
			return std::nullopt;
		}
		const std::optional<std::vector<SpirvResource>> resources = readSpirvResources(*code);
		if (!resources) {
			printError(spirv, "is not SPIR-V: was it compiled with -spirv?");
			return std::nullopt;
		}
		if (const std::optional<std::string> error = findBindingError(bindings, *resources)) {
			printError(shown, error->c_str());
			return std::nullopt;
		}
		return code;
	}
}

int main(int argc, char** argv)
{
	const std::optional<ToolOptions> options = parseArguments(argc, argv);
	if (!options) {
		return 1;
	}

	// The file named in the messages about the shader itself.
	const std::filesystem::path& shown = options->source.empty() ? options->input : options->source;

	std::optional<std::vector<std::byte>> dxil = readFile(options->input);
	if (!dxil) {
		printError(options->input, "could not read the compiled shader");
		return 1;
	}

	const ComPtr<IDxcUtils> utils = loadDxcUtils(options->dxcDir);
	if (!utils) {
		return 1;
	}

	HRESULT hr = S_OK;
	const ComPtr<ID3D12ShaderReflection> reflection = reflect(utils.Get(), *dxil, hr);
	if (!reflection) {
		printError(shown, "DXC could not read its reflection: is it a DXIL container compiled without -Qstrip_reflect?", hr);
		return 1;
	}

	std::optional<std::vector<ShaderBinding>> bindings = collectBindings(reflection.Get(), options->stage, options->isSurface, shown);
	if (!bindings || (options->isSurface && !checkSurfaceSlots(*bindings, shown))) {
		return 1;
	}

	if (options->stage == ShaderStage::Vertex && !checkVertexInputs(reflection.Get(), shown)) {
		return 1;
	}

	std::optional<std::vector<std::byte>> spirv;
	if (!options->spirv.empty()) {
		spirv = readCheckedSpirv(options->spirv, *bindings, shown);
		if (!spirv) {
			return 1;
		}
	}

	ShaderBytecode shader;
	shader.stage = options->stage;
	shader.code = std::move(*dxil);
	shader.bindings = std::move(*bindings);

	// Written last, once everything is checked: a failed run leaves no .shader for the build to trust.
	if (!writeShaderFile(options->output, shader, ShaderFormat::DXIL)) {
		return 1;
	}
	if (spirv) {
		// The same stage and the same bindings: only the code is another.
		shader.code = std::move(*spirv);
		if (!writeShaderFile(options->spirvOutput, shader, ShaderFormat::SPIRV)) {
			return 1;
		}
	}

	return 0;
}
