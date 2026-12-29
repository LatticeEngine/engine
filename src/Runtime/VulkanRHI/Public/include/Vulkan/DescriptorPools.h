#pragma once

/// @file
/// Where the descriptor sets of a command list come from (ADR-0027, section 7).

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"

namespace lattice::vulkan {
	/// Gives descriptor sets, and takes them all back at once. A set says where the resources of a draw are: "the constant
	/// buffer 0 is there". Its layout, in the pipeline, only says that there is a constant buffer at 0. As a descriptor
	/// table of D3D12, taken in a heap.
	///
	/// A pool of Vulkan has a fixed size: when one is empty, there is another.
	class DescriptorPools {
	public:
		/// How many sets one pool gives.
		static constexpr std::uint32_t kSetsPerPool = 256;

		/// Creates no pool yet. Both must live longer than the pools.
		DescriptorPools(const Instance& instance, const LogicalDevice& device) noexcept : _instance(instance), _device(device) {}
		/// Destroys the pools, and the sets with them. The GPU must have finished.
		~DescriptorPools();
		DescriptorPools(const DescriptorPools&) = delete;
		DescriptorPools& operator=(const DescriptorPools&) = delete;

		/// A set with this layout, empty: vkUpdateDescriptorSets must fill it before a draw. VK_NULL_HANDLE, after an error in the
		/// log, if there is no memory left.
		[[nodiscard]] VkDescriptorSet allocate(VkDescriptorSetLayout layout);
		/// Takes every set back. The GPU must have finished with them.
		void reset();

		/// How many pools there are. For the tests.
		[[nodiscard]] std::size_t poolCount() const noexcept { return _pools.size(); }

	private:
		/// Another pool, at the end. False after an error in the log.
		bool addPool();

		const Instance& _instance;
		const LogicalDevice& _device;
		std::vector<VkDescriptorPool> _pools;
		std::size_t _current{ 0 };	// the one that gives the sets: those before are empty
	};
}
