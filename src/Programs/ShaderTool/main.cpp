/// @file
/// lattice_shader_tool (ADR-0018, section 4): reads a .dxil compiled by DXC, finds the resources
/// it reads and their names by reflection, and writes the .shader container that loadShader reads.
///
///     lattice_shader_tool --dxc-dir <folder of dxc.exe> --stage vs|ps|cs
///                         --input <file.dxil> --output <file.shader> [--source <file.hlsl>]
///                         [--kind shader|surface]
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

#include "RHI/Shader.h"
#include "RHI/ShaderFile.h"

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
	using Microsoft::WRL::ComPtr;

	/// What the command line asks for.
	struct ToolOptions {
		std::filesystem::path dxcDir;	///< where dxcompiler.dll is: next to dxc.exe
		std::filesystem::path input;	///< the .dxil written by DXC
		std::filesystem::path output;	///< the .shader to write
		std::filesystem::path source;	///< optional: the .hlsl file, named in the messages
		ShaderStage stage{ShaderStage::Vertex};
		bool isSurface = false;			///< a surface shader, between the two files of the engine
	};

	void printUsage()
	{
		std::fputs("usage: lattice_shader_tool --dxc-dir <folder> --stage vs|ps|cs --input <file.dxil> --output <file.shader> [--source <file.hlsl>] [--kind shader|surface]\n", stderr);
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

	/// The kind of binding of a resource, or nothing for one the engine cannot bind: UAVs, buffers,
	/// cube maps, volumes, texture arrays, textures of integers, comparison samplers (ADR-0020,
	/// section 8).
	std::optional<ShaderBindingKind> bindingKind(const D3D12_SHADER_INPUT_BIND_DESC& bind)
	{
		switch (bind.Type) {
		case D3D_SIT_CBUFFER:
			return ShaderBindingKind::ConstantBuffer;
		case D3D_SIT_TEXTURE:
			// Buffer<float4>, TextureCube and the others have this type too.
			if (bind.Dimension == D3D_SRV_DIMENSION_TEXTURE2D
				&& bind.ReturnType != D3D_RETURN_TYPE_UINT && bind.ReturnType != D3D_RETURN_TYPE_SINT) {
				return ShaderBindingKind::Texture;
			}
			return std::nullopt;
		case D3D_SIT_SAMPLER:
			if ((bind.uFlags & D3D_SIF_COMPARISON_SAMPLER) == 0) {
				return ShaderBindingKind::Sampler;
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

	/// The resources the shader reads, as bindings. Prints an error naming the resource, and returns
	/// nothing, for anything the engine cannot bind (ADR-0018, section 4; ADR-0020, section 8).
	std::optional<std::vector<ShaderBinding>> collectBindings(ID3D12ShaderReflection* reflection, const std::filesystem::path& input)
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
					"uses %s: the engine binds only cbuffer, Texture2D of floats and SamplerState (ADR-0020)", bind.Name);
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

			// Only a constant buffer has a size and members.
			ShaderBinding binding{*kind, static_cast<std::uint8_t>(bind.BindPoint), 0, bind.Name, {}};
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
	/// What the names of the engine's own resources start with.
	constexpr std::string_view kEnginePrefix = "Lattice";

	/// Whether a surface shader only reads its own slots, the engine's resources aside. Prints an
	/// error naming the resource if not.
	bool checkSurfaceSlots(const std::vector<ShaderBinding>& bindings, const std::filesystem::path& input)
	{
		char message[256];
		for (const ShaderBinding& binding : bindings) {
			bool isSurfaceSlot = false;
			switch (binding.kind) {
			case ShaderBindingKind::ConstantBuffer: isSurfaceSlot = binding.slot == kSurfaceConstantSlot; break;
			case ShaderBindingKind::Texture:        isSurfaceSlot = binding.slot < kSurfaceTextureSlots; break;
			case ShaderBindingKind::Sampler:        isSurfaceSlot = binding.slot < kSurfaceSamplerSlots; break;
			}

			if (!isSurfaceSlot && !binding.name.starts_with(kEnginePrefix)) {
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

	std::optional<std::vector<ShaderBinding>> bindings = collectBindings(reflection.Get(), shown);
	if (!bindings || (options->isSurface && !checkSurfaceSlots(*bindings, shown))) {
		return 1;
	}

	ShaderBytecode shader;
	shader.stage = options->stage;
	shader.code = std::move(*dxil);
	shader.bindings = std::move(*bindings);

	// Written last, in one go: a failed run leaves no partial .shader for the build to trust.
	const std::vector<std::byte> file = lattice::rhi::encodeShaderFile(shader, ShaderFormat::DXIL);
	if (!writeFile(options->output, file)) {
		printError(options->output, "could not write the shader file");
		std::error_code ignored;
		std::filesystem::remove(options->output, ignored);
		return 1;
	}

	return 0;
}
