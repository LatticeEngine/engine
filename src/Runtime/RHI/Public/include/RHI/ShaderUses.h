#pragma once

/// @file
/// What the shaders of a pipeline read and write, all together. For the backends: their command lists check it before a draw.

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "RHI/ShaderFile.h"

namespace lattice::rhi {
	/// The registers that the shaders of one pipeline use, and what they expect there.
	struct ShaderUses {
		/// The constant buffers read: bit N for register bN.
		std::uint32_t constantsRead{ 0 };
		/// For each slot, the bytes the shaders read there; 0 for a slot they do not read. The
		/// command list checks them before a draw.
		std::array<std::uint32_t, kMaxConstantBufferSlots> constantSizes{};
		/// The t registers read as textures: bit N for register tN.
		std::uint32_t texturesRead{ 0 };
		/// The ones of texturesRead that are read as cubes.
		std::uint32_t cubesRead{ 0 };
		/// The t registers read as buffers: never one of texturesRead.
		std::uint32_t buffersRead{ 0 };
		/// For each t register of buffersRead, the bytes of one element in the shader.
		std::array<std::uint32_t, kMaxTextureSlots> bufferStrides{};
		/// The sampler slots the shaders read: bit N for register sN.
		std::uint32_t samplersRead{ 0 };
		/// The u registers used as buffers: bit N for register uN.
		std::uint32_t storageBuffersUsed{ 0 };
		/// The u registers used as textures: never one of storageBuffersUsed.
		std::uint32_t storageTexturesUsed{ 0 };
		/// The ones of storageTexturesUsed that write the faces of a cube.
		std::uint32_t cubesWritten{ 0 };
		/// For each u register of storageBuffersUsed, the bytes of one element in the shader.
		std::array<std::uint32_t, kMaxStorageSlots> storageStrides{};
	};

	/// What these shaders, those of one pipeline, use together. Nothing, after an error in the log, if a slot is too far, if two
	/// shaders do not agree on what is in one, or if another one than a compute shader writes to a resource.
	/// @param name Of the pipeline, for the error.
	[[nodiscard]] std::optional<ShaderUses> usesOf(std::span<const ShaderBytecode* const> shaders, std::string_view name);
}
