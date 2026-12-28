#pragma once

/// @file
/// Shaders in the RHI: compiled bytecode and the resources it reads, loaded from the shaders/
/// folder next to the executable (ADR-0017, section 5; ADR-0018, section 4). There is no shader
/// object: the bytecode goes into a pipeline description.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "RHI/Backend.h"

namespace lattice::rhi {
	/// The stage of the pipeline a shader runs at. Its suffix in file names: vs, ps, cs.
	enum class ShaderStage : std::uint8_t {
		Vertex = 0,		///< once per vertex: Triangle.vs.hlsl
		Pixel = 1,		///< once per covered pixel: Triangle.ps.hlsl
		Compute = 2		///< outside the draw pipeline: Name.cs.hlsl
	};

	/// What kind of resource a shader uses through a binding (ADR-0018; ADR-0020, section 8; ADR-0022,
	/// section 4). Its register letter says which slots it takes: b0, t0, s0 and u0 are four different
	/// ones, but a Texture and a Buffer cannot both be at t0. The numbers are written in the .shader
	/// files: a new kind goes at the end.
	enum class ShaderBindingKind : std::uint8_t {
		ConstantBuffer = 0,	///< a cbuffer at register bN, set with CommandList::setConstants
		Texture = 1,		///< a Texture2D at register tN
		Sampler = 2,		///< a SamplerState at register sN
		Buffer = 3,			///< a StructuredBuffer at register tN, read only
		StorageBuffer = 4,	///< a RWStructuredBuffer at register uN, read and written
		StorageTexture = 5,	///< a RWTexture2D at register uN, written
		TextureCube = 6,	///< a TextureCube at register tN, read by a direction (ADR-0025, section 6)
		StorageTextureArray = 7	///< a RWTexture2DArray at register uN: the six faces of a cube, written
	};

	/// The type of a member of a constant buffer (ADR-0021, section 6): those a material can set by
	/// name, and Other for all the rest.
	enum class ShaderValueType : std::uint8_t {
		Other = 0,		///< a matrix, an array, a structure, an integer...: set with the whole buffer only
		Float = 1,		///< float
		Float2 = 2,		///< float2
		Float3 = 3,		///< float3
		Float4 = 4		///< float4
	};

	/// The bytes of a value of this type; 0 for Other, whose size is not known.
	[[nodiscard]] constexpr std::uint32_t valueSize(ShaderValueType type) noexcept
	{
		switch (type) {
		case ShaderValueType::Other:  return 0;
		case ShaderValueType::Float:  return 4;
		case ShaderValueType::Float2: return 8;
		case ShaderValueType::Float3: return 12;
		case ShaderValueType::Float4: return 16;
		}
		return 0;
	}

	/// One member of a constant buffer: float roughness; in a cbuffer (ADR-0021, section 6).
	struct ShaderMember {
		std::string name;			///< as written in the HLSL
		ShaderValueType type{ ShaderValueType::Other };
		std::uint32_t offset{ 0 };	///< where it starts in the buffer, in bytes, as HLSL packs it
	};

	/// One resource a shader uses, found by reflection when the shader is built (ADR-0018,
	/// section 4).
	struct ShaderBinding {
		ShaderBindingKind kind{ ShaderBindingKind::ConstantBuffer };
		std::uint8_t slot{ 0 };		///< the register number: 2 for register(b2)
		std::uint32_t size{ 0 };	///< the bytes the shader reads, as HLSL packs its cbuffer; of one element for a Buffer or a StorageBuffer; 0 for a texture or a sampler
		std::string name;			///< as written in the HLSL (ADR-0021, section 6)
		std::vector<ShaderMember> members;	///< of a constant buffer, those the shader does not read included; empty for the others
	};

	/// One compiled shader, in the format of one backend (DXIL for D3D12, SPIR-V for Vulkan), with its bindings.
	struct ShaderBytecode {
		ShaderStage stage{ShaderStage::Vertex};
		std::vector<std::byte> code;	///< the bytecode, as the backend's API takes it
		std::vector<ShaderBinding> bindings;	///< the resources it uses, in no particular order
	};

	

	/// Reads the .shader file shaders/<name>.<stage>.<backend>.shader next to the executable:
	/// loadShader(Backend::D3D12, "Triangle", ShaderStage::Vertex) reads
	/// shaders/Triangle.vs.d3d12.shader, and Backend::Vulkan shaders/Triangle.vs.vulkan.shader. OpenGL has
	/// no compiled shaders for now.
	/// On failure (a backend without shaders, a missing, unreadable or invalid file, a file of
	/// another stage) logs an error with the full path, in category Renderer, and returns nothing.
	[[nodiscard]] std::optional<ShaderBytecode> loadShader(Backend backend, std::string_view name, ShaderStage stage);
}
