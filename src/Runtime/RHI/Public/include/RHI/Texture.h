#pragma once

/// @file
/// Textures: images in GPU memory, described by a TextureDesc and created by
/// Device::createTexture (ADR-0019, section 2; ADR-0020, section 2).

#include <algorithm>
#include <bit>
#include <cstdint>
#include <span>
#include <string_view>

#include "Math/Vector.h"
#include "RHI/Format.h"

namespace lattice::rhi {
	/// The largest width or height of a texture, in pixels: the limit of Direct3D 12.
	inline constexpr std::uint32_t kMaxTextureSize = 16384;

	/// How many levels a texture of this size can have, down to 1 x 1: 1 + log2 of its larger side.
	[[nodiscard]] constexpr std::uint32_t maxTextureLevels(std::uint32_t width, std::uint32_t height) noexcept
	{
		return static_cast<std::uint32_t>(std::bit_width(std::max(width, height)));
	}

	/// What a texture is for. It decides how the backend creates it and where it can be bound.
	enum class TextureUsage : std::uint8_t {
		DepthTarget = 0,	///< the depth of each pixel drawn, to hide what is behind
		Sampled = 1,		///< an image the shaders read, filled once at its creation (ADR-0020)
		RenderTarget = 2	///< drawn into, then read by the shaders, with a barrier between the two (ADR-0021)
	};

	/// The pixels of one level of a texture: level 0 is the full image, each next one (a mipmap) is
	/// half as wide and half as high, never less than 1 pixel.
	struct TextureLevel {
		const void* data{ nullptr };	///< the rows from top to bottom, copied by createTexture
		std::uint32_t rowPitch{ 0 };	///< bytes from one row to the next; 0: nothing between them
	};

	/// Everything needed to create a texture.
	struct TextureDesc {
		TextureUsage usage{ TextureUsage::DepthTarget };
		Format format{ Format::Unknown };	///< of one pixel; D32Float for a depth target, RGBA8Unorm or RGBA8UnormSrgb for a sampled texture, those two or RGBA16Float for a render target
		std::uint32_t width{ 0 };			///< in pixels, from 1 to kMaxTextureSize
		std::uint32_t height{ 0 };			///< in pixels, from 1 to kMaxTextureSize
		/// The pixels of a sampled texture, from the full image down: one level is enough, and the
		/// chain can stop before 1 x 1, but not go past it (maxTextureLevels). Empty for a depth target.
		std::span<const TextureLevel> levels;
		/// For a RenderTarget: the colour clearRenderTarget will give it. Another one works, but can be
		/// slower, and the D3D12 debug layer warns about it.
		math::Vec4 clearColor{ 0.0f, 0.0f, 0.0f, 1.0f };
		std::string_view name;				///< shown by PIX and RenderDoc (ADR-0016, section 7); optional
	};
}
