#include "Vulkan/MemoryAllocator.h"

#include <algorithm>
#include <limits>

#include "LatticeAssert.h"
#include "Logging/Logger.h"
#include "Memory/RangeAllocator.h"

namespace lattice::vulkan {
	struct MemoryAllocator::Block {
		VkDeviceMemory memory{ VK_NULL_HANDLE };
		VkDeviceSize size{ 0 };
		std::byte* mapped{ nullptr };
		std::uint32_t type{ 0 };
		MemoryContent content{ MemoryContent::Buffer };
		bool isShared{ false };				// false: a large resource has it all
		memory::RangeAllocator places;		// in bytes; empty if it is not shared
	};

	std::optional<std::uint32_t> chooseMemoryType(const VkPhysicalDeviceMemoryProperties& properties, std::uint32_t allowed, MemoryUse use)
	{
		constexpr VkMemoryPropertyFlags kLocal = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;		// in the card
		constexpr VkMemoryPropertyFlags kVisible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;		// the program can reach it
		constexpr VkMemoryPropertyFlags kCoherent = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;	// without telling Vulkan each time
		constexpr VkMemoryPropertyFlags kCached = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;		// fast for the program to read

		std::optional<std::uint32_t> best;
		int bestCost = std::numeric_limits<int>::max();
		for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
			const VkMemoryPropertyFlags flags = properties.memoryTypes[i].propertyFlags;
			if ((allowed & (1u << i)) == 0)
				continue;
			// The others are for special uses, and some need an extension.
			if ((flags & ~(kLocal | kVisible | kCoherent | kCached)) != 0)
				continue;
			if (use != MemoryUse::Gpu && (flags & (kVisible | kCoherent)) != (kVisible | kCoherent))
				continue;

			// What we would rather not have. A card often has little memory that both reach: we leave it to who needs it.
			int cost = 0;
			switch (use) {
			case MemoryUse::Gpu:
				cost = ((flags & kLocal) ? 0 : 2) + ((flags & kVisible) ? 1 : 0);
				break;
			case MemoryUse::Upload:
				cost = ((flags & kLocal) ? 2 : 0) + ((flags & kCached) ? 1 : 0);
				break;
			case MemoryUse::Readback:
				cost = ((flags & kCached) ? 0 : 2) + ((flags & kLocal) ? 1 : 0);
				break;
			}
			// The first one if they are equal: Vulkan gives the fastest first.
			if (cost < bestCost) {
				best = i;
				bestCost = cost;
			}
		}
		return best;
	}

	MemoryAllocator::MemoryAllocator(const Instance& instance, const PhysicalDevice& card, const LogicalDevice& device)
		: _functions(instance.functions()), _device(device.handle())
	{
		_functions.vkGetPhysicalDeviceMemoryProperties(card.handle, &_properties);
	}

	MemoryAllocator::~MemoryAllocator()
	{
		std::size_t used = 0;
		for (const std::unique_ptr<Block>& block : _blocks) {
			if (!block->isShared || block->places.freeCount() != kBlockSize)
				++used;
			_functions.vkFreeMemory(_device, block->memory, nullptr);	// it is unmapped too
		}
		if (used > 0)
			LATTICE_LOG_WARN(Renderer, "{} blocks of video memory still held resources when the device was destroyed", used);
	}

	std::optional<Allocation> MemoryAllocator::allocate(const VkMemoryRequirements& requirements, MemoryUse use, MemoryContent content)
	{
		const std::optional<std::uint32_t> type = chooseMemoryType(_properties, requirements.memoryTypeBits, use);
		if (!type) {
			LATTICE_LOG_ERROR(Renderer, "The graphics card has no memory for this use ({}, types 0x{:X})", static_cast<int>(use), requirements.memoryTypeBits);
			return std::nullopt;
		}

		if (requirements.size > kBlockSize / 2) {
			const Block* const block = addBlock(*type, content, requirements.size, false);
			if (block == nullptr)
				return std::nullopt;
			return Allocation{ block->memory, 0, requirements.size, block->mapped };
		}

		const std::uint32_t size = static_cast<std::uint32_t>(requirements.size);
		const std::uint32_t alignment = static_cast<std::uint32_t>(requirements.alignment);
		const auto place = [&](Block& block) -> std::optional<Allocation> {
			const std::optional<std::uint32_t> offset = block.places.allocate(size, alignment);
			if (!offset)
				return std::nullopt;
			return Allocation{ block.memory, *offset, size, block.mapped != nullptr ? block.mapped + *offset : nullptr };
		};

		for (const std::unique_ptr<Block>& block : _blocks) {
			if (!block->isShared || block->type != *type || block->content != content)
				continue;
			if (const std::optional<Allocation> found = place(*block))
				return found;
		}
		Block* const block = addBlock(*type, content, kBlockSize, true);
		return block != nullptr ? place(*block) : std::nullopt;
	}

	void MemoryAllocator::release(const Allocation& allocation)
	{
		const auto found = std::find_if(_blocks.begin(), _blocks.end(), [&](const std::unique_ptr<Block>& block) { return block->memory == allocation.memory; });
		LATTICE_ASSERT(found != _blocks.end(), Renderer, "MemoryAllocator: this piece is not of this allocator");
		if (found == _blocks.end())
			return;

		Block& block = **found;
		if (block.isShared) {
			block.places.release(static_cast<std::uint32_t>(allocation.offset), static_cast<std::uint32_t>(allocation.size));
			if (block.places.freeCount() != kBlockSize)
				return;
			// Empty. The last one of its kind stays: the next resource will want it.
			const auto isSameKind = [&](const std::unique_ptr<Block>& other) {
				return other->isShared && other->type == block.type && other->content == block.content;
			};
			if (std::count_if(_blocks.begin(), _blocks.end(), isSameKind) == 1)
				return;
		}
		_functions.vkFreeMemory(_device, block.memory, nullptr);
		_blocks.erase(found);
	}

	MemoryAllocator::Block* MemoryAllocator::addBlock(std::uint32_t type, MemoryContent content, VkDeviceSize size, bool isShared)
	{
		const VkMemoryType& chosen = _properties.memoryTypes[type];
		const VkDeviceSize heapSize = _properties.memoryHeaps[chosen.heapIndex].size;
		if (size > heapSize) {
			LATTICE_LOG_ERROR(Renderer, "{} MiB of memory asked for, but there are only {} MiB of this type", size >> 20, heapSize >> 20);
			return nullptr;
		}

		VkMemoryAllocateInfo info{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
		info.allocationSize = size;
		info.memoryTypeIndex = type;
		VkDeviceMemory memory = VK_NULL_HANDLE;
		const VkResult result = _functions.vkAllocateMemory(_device, &info, nullptr, &memory);
		if (result != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not get {} MiB of video memory (VkResult {})", size >> 20, static_cast<int>(result));
			return nullptr;
		}

		// Once for all, and until the end: Vulkan allows it, and it costs nothing.
		void* mapped = nullptr;
		if ((chosen.propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0) {
			const VkResult opened = _functions.vkMapMemory(_device, memory, 0, VK_WHOLE_SIZE, 0, &mapped);
			if (opened != VK_SUCCESS) {
				LATTICE_LOG_ERROR(Renderer, "Could not open a block of video memory to the program (VkResult {})", static_cast<int>(opened));
				_functions.vkFreeMemory(_device, memory, nullptr);
				return nullptr;
			}
		}

		_blocks.push_back(std::make_unique<Block>(Block{ memory, size, static_cast<std::byte*>(mapped), type, content, isShared,
			memory::RangeAllocator(isShared ? kBlockSize : 0) }));
		return _blocks.back().get();
	}
}
