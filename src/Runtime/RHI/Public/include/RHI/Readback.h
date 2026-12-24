#pragma once

/// @file
/// Reading pixels back: the copy of a texture the GPU makes for the CPU, asked for with
/// CommandList::readTexture and collected with Device::takeReadback (ADR-0020, section 5).

#include <cstddef>
#include <cstdint>
#include <vector>

#include "RHI/Format.h"

namespace lattice::rhi {
	/// The pixels of one level of a texture, copied to memory the CPU owns.
	struct ReadbackData {
		Format format{ Format::Unknown };	///< of one pixel: the format of the texture
		std::uint32_t width{ 0 };			///< in pixels
		std::uint32_t height{ 0 };			///< in pixels
		/// The rows from top to bottom, with nothing between them: pixel (x, y) of a format of
		/// 4 bytes starts at (y * width + x) * 4.
		std::vector<std::byte> pixels;
	};
}
