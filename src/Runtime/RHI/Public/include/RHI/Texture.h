#pragma once

/// @file
/// Textures: images in GPU memory, described by a TextureDesc and created by
/// Device::createTexture (ADR-0019, section 2).

#include <cstdint>
#include <string_view>

#include "RHI/Format.h"

namespace lattice::rhi {
	/// The largest width or height of a texture, in pixels: the limit of Direct3D 12.
	inline constexpr std::uint32_t kMaxTextureSize = 16384;

	/// What a texture is for. It decides how the backend creates it and where it can be bound.
	enum class TextureUsage : std::uint8_t {
		DepthTarget = 0		///< the depth of each pixel drawn, to hide what is behind
	};

	/// Everything needed to create a texture.
	struct TextureDesc {
		TextureUsage usage{ TextureUsage::DepthTarget };
		Format format{ Format::Unknown };	///< of one pixel; a depth target must be D32Float
		std::uint32_t width{ 0 };			///< in pixels, from 1 to kMaxTextureSize
		std::uint32_t height{ 0 };			///< in pixels, from 1 to kMaxTextureSize
		std::string_view name;				///< shown by PIX and RenderDoc (ADR-0016, section 7); optional
	};
}
