#pragma once

/// @file
/// What a rhi::TextureHandle stands for in the Vulkan backend.

#include "RHI/Format.h"
#include "RHI/Handle.h"
#include "RHI/Pool.h"
#include "Vulkan/Functions.h"

namespace lattice::vulkan {
	/// An image of the graphics card. Only those of a swap chain for now, which owns them: nothing is destroyed here.
	struct Texture {
		VkImage image{ VK_NULL_HANDLE };		///< the pixels
		VkImageView view{ VK_NULL_HANDLE };		///< to draw into it: the render target view of D3D12
		VkExtent2D size{};						///< in pixels
		rhi::Format format{ rhi::Format::Unknown };	///< that a pipeline must match
	};

	/// The textures of a device, found by their handle.
	using Textures = rhi::Pool<rhi::TextureTag, Texture>;
}
