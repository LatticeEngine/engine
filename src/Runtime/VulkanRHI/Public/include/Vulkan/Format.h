#pragma once

/// @file
/// The formats of the RHI, for Vulkan.

#include "RHI/Format.h"
#include "Vulkan/Functions.h"

namespace lattice::vulkan {
	/// The VkFormat of an rhi::Format.
	[[nodiscard]] inline VkFormat toVulkan(rhi::Format format) noexcept
	{
		switch (format) {
		case rhi::Format::Unknown: return VK_FORMAT_UNDEFINED;
		case rhi::Format::RGBA8Unorm: return VK_FORMAT_R8G8B8A8_UNORM;
		case rhi::Format::RG32Float: return VK_FORMAT_R32G32_SFLOAT;
		case rhi::Format::RGB32Float: return VK_FORMAT_R32G32B32_SFLOAT;
		case rhi::Format::RGBA32Float: return VK_FORMAT_R32G32B32A32_SFLOAT;
		case rhi::Format::D32Float: return VK_FORMAT_D32_SFLOAT;
		case rhi::Format::RGBA8UnormSrgb: return VK_FORMAT_R8G8B8A8_SRGB;
		case rhi::Format::RGBA16Float: return VK_FORMAT_R16G16B16A16_SFLOAT;
		case rhi::Format::R32Float: return VK_FORMAT_R32_SFLOAT;
		case rhi::Format::R32Uint: return VK_FORMAT_R32_UINT;
		case rhi::Format::RG16Float: return VK_FORMAT_R16G16_SFLOAT;
		case rhi::Format::BC5Unorm: return VK_FORMAT_BC5_UNORM_BLOCK;
		case rhi::Format::BC7Unorm: return VK_FORMAT_BC7_UNORM_BLOCK;
		case rhi::Format::BC7UnormSrgb: return VK_FORMAT_BC7_SRGB_BLOCK;
		case rhi::Format::BGRA8UnormSrgb: return VK_FORMAT_B8G8R8A8_SRGB;
		case rhi::Format::R8Unorm: return VK_FORMAT_R8_UNORM;
		}
		return VK_FORMAT_UNDEFINED;
	}
}
