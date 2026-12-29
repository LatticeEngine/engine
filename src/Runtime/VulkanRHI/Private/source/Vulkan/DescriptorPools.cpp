#include "Vulkan/DescriptorPools.h"

#include <iterator>

#include "Logging/Logger.h"
#include "RHI/ShaderFile.h"

namespace lattice::vulkan {
	DescriptorPools::~DescriptorPools()
	{
		for (const VkDescriptorPool pool : _pools)
			_instance.functions().vkDestroyDescriptorPool(_device.handle(), pool, nullptr);
	}

	VkDescriptorSet DescriptorPools::allocate(VkDescriptorSetLayout layout)
	{
		for (;;) {
			const bool isNew = _current == _pools.size();
			if (isNew && !addPool())
				return VK_NULL_HANDLE;

			VkDescriptorSetAllocateInfo info{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
			info.descriptorPool = _pools[_current];
			info.descriptorSetCount = 1;
			info.pSetLayouts = &layout;
			VkDescriptorSet set = VK_NULL_HANDLE;
			const VkResult allocated = _instance.functions().vkAllocateDescriptorSets(_device.handle(), &info, &set);
			if (allocated == VK_SUCCESS)
				return set;
			// Empty: the next one. But a new pool is not empty.
			const bool isEmpty = allocated == VK_ERROR_OUT_OF_POOL_MEMORY || allocated == VK_ERROR_FRAGMENTED_POOL;
			if (!isEmpty || isNew) {
				LATTICE_LOG_ERROR(Renderer, "Could not create a Vulkan descriptor set (VkResult {})", static_cast<int>(allocated));
				return VK_NULL_HANDLE;
			}
			++_current;
		}
	}

	void DescriptorPools::reset()
	{
		for (const VkDescriptorPool pool : _pools)
			_instance.functions().vkResetDescriptorPool(_device.handle(), pool, 0);		// it cannot fail
		_current = 0;
	}

	bool DescriptorPools::addPool()
	{
		// What all the sets of a pool can hold together. Most have a few of each, but one with all of them must fit.
		constexpr VkDescriptorPoolSize sizes[] = {
			{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, kSetsPerPool * 4 },
			{ VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kSetsPerPool * 8 },
			{ VK_DESCRIPTOR_TYPE_SAMPLER, kSetsPerPool * 4 },
			{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kSetsPerPool * 4 },	// those only read, too
			{ VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, kSetsPerPool * 2 },
		};
		static_assert(kSetsPerPool * 4 >= rhi::kMaxConstantBufferSlots && kSetsPerPool * 8 >= rhi::kMaxTextureSlots && kSetsPerPool * 4 >= rhi::kMaxSamplerSlots
			&& kSetsPerPool * 4 >= rhi::kMaxTextureSlots + rhi::kMaxStorageSlots && kSetsPerPool * 2 >= rhi::kMaxStorageSlots);
		VkDescriptorPoolCreateInfo info{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
		info.maxSets = kSetsPerPool;
		info.poolSizeCount = static_cast<std::uint32_t>(std::size(sizes));
		info.pPoolSizes = sizes;
		VkDescriptorPool pool = VK_NULL_HANDLE;
		const VkResult created = _instance.functions().vkCreateDescriptorPool(_device.handle(), &info, nullptr, &pool);
		if (created != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not create a Vulkan descriptor pool (VkResult {})", static_cast<int>(created));
			return false;
		}
		_pools.push_back(pool);
		return true;
	}
}
