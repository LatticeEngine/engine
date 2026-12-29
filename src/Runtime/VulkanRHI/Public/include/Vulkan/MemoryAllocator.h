#pragma once

/// @file
/// The video memory of the Vulkan backend: large blocks, shared by the buffers and the textures (ADR-0027, section 8).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"
#include "Vulkan/PhysicalDevice.h"

namespace lattice::vulkan {
	/// Who reads and writes a piece of memory. It decides where it is: a graphics card has its own memory, and the one of
	/// the computer that both can reach. The heaps of D3D12.
	enum class MemoryUse : std::uint8_t {
		Gpu = 0,		///< the GPU only: its own memory, the fastest. D3D12_HEAP_TYPE_DEFAULT
		Upload = 1,		///< the program writes, the GPU reads: D3D12_HEAP_TYPE_UPLOAD
		Readback = 2	///< the GPU writes, the program reads: D3D12_HEAP_TYPE_READBACK
	};

	/// What goes there. Vulkan asks for a distance between a buffer and a texture: they never share a block.
	enum class MemoryContent : std::uint8_t {
		Buffer = 0,
		Texture = 1
	};

	/// The best type of memory of a card for a use: its place in properties.memoryTypes. Nothing if none works.
	/// @param allowed VkMemoryRequirements::memoryTypeBits: bit i is on if the resource can be in the type i.
	[[nodiscard]] std::optional<std::uint32_t> chooseMemoryType(const VkPhysicalDeviceMemoryProperties& properties, std::uint32_t allowed, MemoryUse use);

	/// A piece of memory, from MemoryAllocator::allocate(). A number of bytes in a block: nothing is destroyed with it.
	struct Allocation {
		VkDeviceMemory memory{ VK_NULL_HANDLE };	///< the whole block, for vkBindBufferMemory and vkBindImageMemory
		VkDeviceSize offset{ 0 };					///< where the piece begins in it
		VkDeviceSize size{ 0 };						///< in bytes
		/// Where the program writes or reads the piece, at any time. nullptr if it cannot, most often with MemoryUse::Gpu.
		std::byte* mapped{ nullptr };
	};

	/// Asks Vulkan for blocks of memory, and cuts them. Some drivers stop at 4096 blocks: one per resource would be too many.
	class MemoryAllocator {
	public:
		static constexpr std::uint32_t kBlockSize = 64 * 1024 * 1024;

		/// Takes no memory yet.
		MemoryAllocator(const Instance& instance, const PhysicalDevice& card, const LogicalDevice& device);
		/// Gives all the blocks back, and logs a warning if some pieces are still used. The device must still be there.
		~MemoryAllocator();
		// Not copied: two objects would give the same blocks back.
		MemoryAllocator(const MemoryAllocator&) = delete;
		MemoryAllocator& operator=(const MemoryAllocator&) = delete;

		/// Finds a place for a resource, in a new block if the others are full. A resource larger than half a block has a
		/// block of its own. Nothing if there is no memory left; the reason is in the log.
		/// @param requirements What Vulkan says of the resource.
		[[nodiscard]] std::optional<Allocation> allocate(const VkMemoryRequirements& requirements, MemoryUse use, MemoryContent content);
		/// Gives a piece back, exactly as allocate() gave it. The resource must be destroyed, and the GPU done with it.
		void release(const Allocation& allocation);

		/// How many blocks Vulkan gave, those of the large resources included.
		[[nodiscard]] std::size_t blockCount() const noexcept { return _blocks.size(); }

	private:
		struct Block;

		/// Asks Vulkan for a block. nullptr if there is no memory left, which is logged.
		Block* addBlock(std::uint32_t type, MemoryContent content, VkDeviceSize size, bool isShared);

		Functions _functions;
		VkDevice _device{ VK_NULL_HANDLE };	// not ours
		VkPhysicalDeviceMemoryProperties _properties{};
		std::vector<std::unique_ptr<Block>> _blocks;	// of all the types; there are few of them
	};
}
