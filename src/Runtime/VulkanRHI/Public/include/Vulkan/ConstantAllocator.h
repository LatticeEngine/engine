#pragma once

/// @file
/// The memory that CommandList::setConstants copies into (ADR-0018, section 2; ADR-0027, section 7).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "Vulkan/Buffer.h"

namespace lattice::vulkan {
	/// Gives memory for the constants of the current frame, that the program writes and the GPU reads. As the one of the D3D12
	/// backend: pages, that are filled from the start to the end, and used again once the GPU has finished their frame.
	class ConstantAllocator {
	public:
		/// The size of one page: 1 MiB.
		static constexpr std::uint32_t kPageSize = 1024 * 1024;
		/// Where constants can start: a multiple of 256 bytes. No card asks for more.
		static constexpr std::uint32_t kAlignment = 256;
		/// The largest constant buffer of the RHI. PhysicalDevice refuses a card that reads less.
		static constexpr std::uint32_t kMaxAllocation = 64 * 1024;

		/// The same bytes, for the program and for the GPU.
		struct Allocation {
			std::byte* bytes{ nullptr };		///< where to write; reading it is very slow
			VkBuffer page{ VK_NULL_HANDLE };	///< the buffer it is in...
			std::uint32_t offset{ 0 };			///< ...and where it starts there
		};

		/// Creates no page yet. All must live longer than the allocator.
		ConstantAllocator(const Instance& instance, const PhysicalDevice& card, const LogicalDevice& device, MemoryAllocator& memory) noexcept
			: _instance(instance), _card(card), _device(device), _memory(memory) {}
		/// Destroys the pages. The GPU must have finished.
		~ConstantAllocator();
		ConstantAllocator(const ConstantAllocator&) = delete;
		ConstantAllocator& operator=(const ConstantAllocator&) = delete;

		/// Room for size bytes, for the current frame. Nothing, after an error in the log, if size is 0 or above kMaxAllocation,
		/// or if there is no memory left.
		[[nodiscard]] std::optional<Allocation> allocate(std::uint32_t size);
		/// The end of a frame, by its number: its pages wait for the GPU, and the next frame has its own.
		void retire(std::uint64_t frame);
		/// The GPU has finished this frame and the ones before: their pages are free.
		void releaseCompleted(std::uint64_t frame);

		/// How many pages there are: used, waiting or free. For the tests.
		[[nodiscard]] std::size_t pageCount() const noexcept { return _current.size() + _retired.size() + _free.size(); }

	private:
		struct Retired {
			Buffer page;
			std::uint64_t frame;
		};

		const Instance& _instance;
		const PhysicalDevice& _card;
		const LogicalDevice& _device;
		MemoryAllocator& _memory;
		std::vector<Buffer> _current;	// of the current frame: the last one is being filled
		std::uint32_t _offset{ 0 };		// where the next constants go in it
		std::vector<Retired> _retired;
		std::vector<Buffer> _free;
	};
}
