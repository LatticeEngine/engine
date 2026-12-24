#pragma once

/// @file
/// From an image in CPU memory to a texture shaders read (ADR-0020, section 6). The Image module does
/// not know the GPU, and the RHI does not know images: this is where they meet.

#include <string_view>

#include "Image/Image.h"
#include "RHI/Device.h"
#include "RHI/Handle.h"

namespace lattice::engine {
	/// Creates a texture with every level image has: call image::generateMips first to get mipmaps.
	/// The pixels are copied, image can go right after the call. An Srgb image gives a texture that
	/// shaders read as linear colours, a Linear one is read as it is.
	/// @param name Shown by PIX and RenderDoc; optional.
	/// @return A null handle if it fails; the reason is in the log. Destroy the texture with
	/// Device::destroy.
	[[nodiscard]] rhi::TextureHandle createTexture(rhi::Device& device, const image::Image& image, std::string_view name = {});
}
