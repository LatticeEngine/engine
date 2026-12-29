#pragma once

/// @file
/// What a rhi::SamplerHandle stands for in the Vulkan backend.

#include <optional>

#include "RHI/Handle.h"
#include "RHI/Pool.h"
#include "RHI/Sampler.h"
#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"

namespace lattice::vulkan {
	/// How a shader reads a texture: it knows no texture, the shader puts them together. The device owns it, until its end.
	struct Sampler {
		VkSampler sampler{ VK_NULL_HANDLE };
		rhi::SamplerDesc desc;		///< what it was created from
	};

	/// The samplers of a device, found by their handle.
	using Samplers = rhi::Pool<rhi::SamplerTag, Sampler>;

	/// What Vulkan asks for a sampler of this description.
	[[nodiscard]] VkSamplerCreateInfo samplerInfoOf(const rhi::SamplerDesc& desc);
	/// Creates a sampler. Nothing if Vulkan refuses; the reason is in the log. vkDestroySampler must follow, in the end.
	/// @pre rhi::isValid(desc).
	[[nodiscard]] std::optional<Sampler> makeSampler(const Instance& instance, const LogicalDevice& device, const rhi::SamplerDesc& desc);
}
