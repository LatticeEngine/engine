#include "Vulkan/Buffer.h"

#include "Logging/Logger.h"

namespace lattice::vulkan {
	std::optional<Buffer> makeBuffer(const Instance& instance, const PhysicalDevice& card, const LogicalDevice& device,
		MemoryAllocator& memory, std::uint64_t size, VkBufferUsageFlags usage, MemoryUse use)
	{
		const Functions& functions = instance.functions();

		// First the buffer, which has no memory: only a size and a use.
		VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
		info.size = size;
		info.usage = usage;
		// Both queues use it without saying so: the RHI has no notion of an owner (ADR-0027, section 7).
		const std::uint32_t families[] = { card.families.graphics, card.families.compute };
		if (families[0] != families[1]) {
			info.sharingMode = VK_SHARING_MODE_CONCURRENT;
			info.queueFamilyIndexCount = 2;
			info.pQueueFamilyIndices = families;
		}
		Buffer buffer;
		buffer.size = static_cast<std::uint32_t>(size);
		const VkResult created = functions.vkCreateBuffer(device.handle(), &info, nullptr, &buffer.buffer);
		if (created != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not create a Vulkan buffer of {} bytes (VkResult {})", size, static_cast<int>(created));
			return std::nullopt;
		}

		// Then a place for it: only Vulkan knows how large and how aligned it must be.
		VkMemoryRequirements requirements{};
		functions.vkGetBufferMemoryRequirements(device.handle(), buffer.buffer, &requirements);
		const std::optional<Allocation> allocation = memory.allocate(requirements, use, MemoryContent::Buffer);
		if (!allocation) {
			functions.vkDestroyBuffer(device.handle(), buffer.buffer, nullptr);
			return std::nullopt;	// the allocator logged why
		}
		buffer.allocation = *allocation;

		// Then one in the other, until the end.
		const VkResult bound = functions.vkBindBufferMemory(device.handle(), buffer.buffer, allocation->memory, allocation->offset);
		if (bound != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not give its memory to a Vulkan buffer (VkResult {})", static_cast<int>(bound));
			destroyBuffer(instance, device, memory, buffer);
			return std::nullopt;
		}
		return buffer;
	}

	void destroyBuffer(const Instance& instance, const LogicalDevice& device, MemoryAllocator& memory, const Buffer& buffer)
	{
		// The memory last: another buffer can take the place at once.
		instance.functions().vkDestroyBuffer(device.handle(), buffer.buffer, nullptr);
		memory.release(buffer.allocation);
	}
}
