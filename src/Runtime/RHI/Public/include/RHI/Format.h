#pragma once

/// @file
/// Format: how the bytes of a pixel or of a vertex field are laid out, the same list for every
/// backend (DXGI_FORMAT for D3D12, VkFormat for Vulkan).

#include <cstdint>

namespace lattice::rhi {
	/// The layout of one element: a pixel of a texture, or one field of a vertex.
	/// The name lists the channels, their size in bits and how they are read: Unorm is an unsigned
	/// integer read as [0, 1], Float a 32-bit float.
	enum class Format : std::uint8_t {
		Unknown = 0,		///< no format: a buffer, or not set
		RGBA8Unorm = 1,		///< 4 x 8 bits read as [0, 1]: data, such as normals
		RG32Float = 2,		///< 2 floats: a texture coordinate
		RGB32Float = 3,		///< 3 floats: a position, a normal, a colour
		RGBA32Float = 4,	///< 4 floats: a colour with alpha
		D32Float = 5,		///< 1 float: the depth of a pixel, for a depth target (ADR-0019)
		RGBA8UnormSrgb = 6	///< RGBA8Unorm holding sRGB colours: linear once read by a shader, converted back when written (ADR-0020). An image of colours, the back buffer
	};
}
