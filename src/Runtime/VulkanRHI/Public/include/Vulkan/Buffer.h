#pragma once

/// @file
/// What a rhi::BufferHandle stands for in the Vulkan backend.

#include <cstdint>
#include <optional>

#include "RHI/Buffer.h"
#include "RHI/Handle.h"
#include "RHI/Pool.h"
#include "Vulkan/Functions.h"
#include "Vulkan/MemoryAllocator.h"

namespace lattice::vulkan {
	/// A buffer and its memory, which Vulkan keeps apart: the VkBuffer says what it is for, the allocation where it is.
	/// The device owns it; the engine only sees its handle.
	struct Buffer {
		VkBuffer buffer{ VK_NULL_HANDLE };
		Allocation allocation;
		std::uint32_t size{ 0 };							///< in bytes
		std::uint32_t stride{ 0 };							///< of one element in bytes: one vertex, or one index (2 or 4)
		rhi::BufferUsage usage{ rhi::BufferUsage::Vertex };	///< what it was created for
	};

	/// Creates a buffer with its memory. Its size is set; the rest is for the caller. Nothing if Vulkan refuses; the reason is
	/// in the log. destroyBuffer() must follow, in the end.
	/// @param usage What Vulkan can do with it.
	/// @param use Who reads and writes it.
	/// @pre size is above 0 and at most 4 GB.
	[[nodiscard]] std::optional<Buffer> makeBuffer(const Instance& instance, const PhysicalDevice& card, const LogicalDevice& device,
		MemoryAllocator& memory, std::uint64_t size, VkBufferUsageFlags usage, MemoryUse use);
	/// Destroys a buffer of makeBuffer() at once, and gives its memory back. The GPU must be done with it.
	void destroyBuffer(const Instance& instance, const LogicalDevice& device, MemoryAllocator& memory, const Buffer& buffer);

	/// The buffers of a device, found by their handle.
	using Buffers = rhi::Pool<rhi::BufferTag, Buffer>;
}
