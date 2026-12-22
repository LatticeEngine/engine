#pragma once

/// @file
/// Shaders in the RHI: compiled bytecode, loaded from the shaders/ folder next to the executable
/// (ADR-0017, section 5). There is no shader object: the bytecode goes into a pipeline description.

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

	/// One compiled shader, in the format of one backend (DXIL for D3D12).
	struct ShaderBytecode {
		ShaderStage stage{ShaderStage::Vertex};
		std::vector<std::byte> code;	///< the file's bytes, as the backend's API takes them
	};

	/// Reads shaders/<name>.<stage>.<extension> next to the executable: loadShader(Backend::D3D12,
	/// "Triangle", ShaderStage::Vertex) reads shaders/Triangle.vs.dxil. The extension comes from
	/// the backend; only D3D12 has compiled shaders for now.
	/// On failure (a backend without shaders, a missing or unreadable file) logs an error with the
	/// full path, in category Renderer, and returns nothing.
	[[nodiscard]] std::optional<ShaderBytecode> loadShader(Backend backend, std::string_view name, ShaderStage stage);
}
