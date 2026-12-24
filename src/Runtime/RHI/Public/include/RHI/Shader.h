#pragma once

/// @file
/// Shaders in the RHI: compiled bytecode and the resources it reads, loaded from the shaders/
/// folder next to the executable (ADR-0017, section 5; ADR-0018, section 4). There is no shader
/// object: the bytecode goes into a pipeline description.

#include <cstddef>
#include <cstdint>
#include <optional>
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

	/// What kind of resource a shader reads through a binding (ADR-0018; ADR-0020, section 8). Each
	/// kind has its own slots: b0, t0 and s0 are three different ones.
	enum class ShaderBindingKind : std::uint8_t {
		ConstantBuffer = 0,	///< a cbuffer at register bN, set with CommandList::setConstants
		Texture = 1,		///< a Texture2D at register tN
		Sampler = 2			///< a SamplerState at register sN
	};

	/// One resource a shader reads, found by reflection when the shader is built (ADR-0018,
	/// section 4).
	struct ShaderBinding {
		ShaderBindingKind kind{ ShaderBindingKind::ConstantBuffer };
		std::uint8_t slot{ 0 };		///< the register number: 2 for register(b2)
		std::uint32_t size{ 0 };	///< the bytes the shader reads, as HLSL packs its cbuffer; 0 for a texture or a sampler
	};

	/// One compiled shader, in the format of one backend (DXIL for D3D12), with its bindings.
	struct ShaderBytecode {
		ShaderStage stage{ShaderStage::Vertex};
		std::vector<std::byte> code;	///< the bytecode, as the backend's API takes it
		std::vector<ShaderBinding> bindings;	///< the resources it reads, in no particular order
	};

	

	/// Reads the .shader file shaders/<name>.<stage>.<backend>.shader next to the executable:
	/// loadShader(Backend::D3D12, "Triangle", ShaderStage::Vertex) reads
	/// shaders/Triangle.vs.d3d12.shader. Only D3D12 has compiled shaders for now.
	/// On failure (a backend without shaders, a missing, unreadable or invalid file, a file of
	/// another stage) logs an error with the full path, in category Renderer, and returns nothing.
	[[nodiscard]] std::optional<ShaderBytecode> loadShader(Backend backend, std::string_view name, ShaderStage stage);
}
