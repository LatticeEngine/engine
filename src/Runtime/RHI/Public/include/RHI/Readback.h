#pragma once

/// @file
/// Reading pixels back: the copy of a texture the GPU makes for the CPU, asked for with
/// CommandList::readTexture and collected with Device::takeReadback (ADR-0020, section 5). The same for
/// the bytes of a buffer, with CommandList::readBuffer (ADR-0022, section 2).

#include <cstddef>
#include <cstdint>
#include <vector>

#include "RHI/Format.h"

namespace lattice::rhi {
	/// The pixels of one level of a texture, copied to memory the CPU owns. Or the bytes of a buffer: format
	/// is then Unknown, width the number of bytes and height 1.
	struct ReadbackData {
		Format format{ Format::Unknown };	///< of one pixel: the format of the texture, which tells the order of the channels: blue is first in BGRA8UnormSrgb
		std::uint32_t width{ 0 };			///< in pixels
		std::uint32_t height{ 0 };			///< in pixels
		/// The rows from top to bottom, with nothing between them: pixel (x, y) starts at
		/// (y * width + x) * bytesPerPixel(format).
		std::vector<std::byte> pixels;
	};
}
