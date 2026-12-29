#include "Vulkan/Sampler.h"

#include "Logging/Logger.h"

namespace lattice::vulkan {
	namespace {
		VkSamplerAddressMode toVulkan(rhi::AddressMode mode)
		{
			switch (mode) {
			case rhi::AddressMode::Repeat: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
			case rhi::AddressMode::Clamp: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
			case rhi::AddressMode::Mirror: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
			}
			return VK_SAMPLER_ADDRESS_MODE_REPEAT;
		}
	}

	VkSamplerCreateInfo samplerInfoOf(const rhi::SamplerDesc& desc)
	{
		VkSamplerCreateInfo info{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
		info.magFilter = desc.filter == rhi::Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;	// seen from close
		info.minFilter = info.magFilter;																// and from far
		info.mipmapMode = desc.mipFilter == rhi::Filter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
		info.addressModeU = toVulkan(desc.addressU);
		info.addressModeV = toVulkan(desc.addressV);
		info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;	// for volumes only
		info.mipLodBias = desc.mipBias;
		info.anisotropyEnable = desc.maxAnisotropy > 1 ? VK_TRUE : VK_FALSE;
		info.maxAnisotropy = static_cast<float>(desc.maxAnisotropy);	// 16 at most, which every card with this feature has
		info.minLod = 0.0f;
		info.maxLod = VK_LOD_CLAMP_NONE;	// every level the texture has
		return info;
	}

	std::optional<Sampler> makeSampler(const Instance& instance, const LogicalDevice& device, const rhi::SamplerDesc& desc)
	{
		const VkSamplerCreateInfo info = samplerInfoOf(desc);
		Sampler sampler;
		sampler.desc = desc;
		const VkResult created = instance.functions().vkCreateSampler(device.handle(), &info, nullptr, &sampler.sampler);
		if (created != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not create a Vulkan sampler (VkResult {})", static_cast<int>(created));
			return std::nullopt;
		}
		return sampler;
	}
}
