#pragma once

/// @file
/// Format: how the bytes of a pixel or of a vertex field are laid out, the same list for every
/// backend (DXGI_FORMAT for D3D12, VkFormat for Vulkan).

#include <cstdint>

namespace lattice::rhi {
	/// The layout of one element: a pixel of a texture, or one field of a vertex.
	/// The name lists the channels, their size in bits and how they are read: Unorm is an unsigned
	/// integer read as [0, 1], Uint one read as it is, Float a floating-point number.
	///
	/// The BC formats are compressed: their pixels are stored by blocks of 4 x 4, and only a sampled texture
	/// can have one (ADR-0026, section 5).
	enum class Format : std::uint8_t {
		Unknown = 0,		///< no format: a buffer, or not set
		RGBA8Unorm = 1,		///< 4 x 8 bits read as [0, 1]: data, such as normals
		RG32Float = 2,		///< 2 floats: a texture coordinate
		RGB32Float = 3,		///< 3 floats: a position, a normal, a colour
		RGBA32Float = 4,	///< 4 floats: a colour with alpha
		D32Float = 5,		///< 1 float: the depth of a pixel, for a depth target (ADR-0019)
		RGBA8UnormSrgb = 6,	///< RGBA8Unorm holding sRGB colours: linear once read by a shader, converted back when written (ADR-0020). An image of colours, the back buffer
		RGBA16Float = 7,	///< 4 floats of 16 bits: a colour that can be above 1, up to 65504, for a render target (ADR-0021)
		R32Float = 8,		///< 1 float: any number, for a storage texture. Unlike the ones above, a compute shader can also read it back where it writes it (ADR-0022)
		R32Uint = 9,		///< 1 unsigned integer, for a storage texture: as R32Float, and with atomic operations. A shader reads it with Load, not through a sampler (ADR-0022)
		RG16Float = 10,		///< 2 floats of 16 bits, for a render target: how far each pixel moved (ADR-0023)
		BC5Unorm = 11,		///< compressed, 2 channels read as [0, 1]: normals, whose third channel the shader computes (ADR-0026)
		BC7Unorm = 12,		///< compressed, 4 channels read as [0, 1]: data, such as occlusion, roughness and metal (ADR-0026)
		BC7UnormSrgb = 13,	///< BC7Unorm holding sRGB colours: linear once read by a shader (ADR-0026)
		BGRA8UnormSrgb = 14,	///< RGBA8UnormSrgb with blue first in memory, the only order many Vulkan drivers offer for the back buffer. The same for a shader: only who reads the bytes sees it (ADR-0027, section 4)
		R8Unorm = 15		///< 1 channel of 8 bits read as [0, 1], for a sampled texture: how much a letter covers each pixel (ADR-0029)
	};

	/// The size of one pixel, or of one field of a vertex; 0 for Unknown, and for the compressed formats,
	/// where a pixel has no bytes of its own: see blockSize.
	[[nodiscard]] constexpr std::uint32_t bytesPerPixel(Format format) noexcept
	{
		switch (format) {
		case Format::Unknown:        return 0;
		case Format::RGBA8Unorm:     return 4;
		case Format::RG32Float:      return 8;
		case Format::RGB32Float:     return 12;
		case Format::RGBA32Float:    return 16;
		case Format::D32Float:       return 4;
		case Format::RGBA8UnormSrgb: return 4;
		case Format::RGBA16Float:    return 8;
		case Format::R32Float:       return 4;
		case Format::R32Uint:        return 4;
		case Format::RG16Float:      return 4;
		case Format::BC5Unorm:       return 0;
		case Format::BC7Unorm:       return 0;
		case Format::BC7UnormSrgb:   return 0;
		case Format::BGRA8UnormSrgb: return 4;
		case Format::R8Unorm:        return 1;
		}
		return 0;
	}

	/// The size of a block of 4 x 4 pixels, for the compressed formats; 0 for the others. A format is
	/// therefore compressed when it is not 0.
	[[nodiscard]] constexpr std::uint32_t blockSize(Format format) noexcept
	{
		switch (format) {
		case Format::BC5Unorm:
		case Format::BC7Unorm:
		case Format::BC7UnormSrgb:
			return 16;
		case Format::Unknown:
		case Format::RGBA8Unorm:
		case Format::RG32Float:
		case Format::RGB32Float:
		case Format::RGBA32Float:
		case Format::D32Float:
		case Format::RGBA8UnormSrgb:
		case Format::RGBA16Float:
		case Format::R32Float:
		case Format::R32Uint:
		case Format::RG16Float:
		case Format::BGRA8UnormSrgb:
		case Format::R8Unorm:
			return 0;
		}
		return 0;
	}
}
