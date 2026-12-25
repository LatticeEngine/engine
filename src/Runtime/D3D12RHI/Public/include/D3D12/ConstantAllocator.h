#pragma once

/// @file
/// ConstantAllocator: the upload memory that CommandList::setConstants copies into (ADR-0018,
/// section 2). A linear allocator over pages of upload heap, recycled by fence value.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

namespace lattice::d3d12 {
	/// Hands out constant buffer memory the GPU reads during the current frame.
	///
	/// Memory comes from pages of kPageSize bytes in an upload heap, mapped once when created and
	/// never unmapped. An allocation rounds its size up to kAlignment and moves the current page's
	/// offset forward; a page that is full is left for a new one. At the end of a frame, retire()
	/// tags every page of the frame, the current one included, with the frame's fence value: the
	/// next frame starts on a fresh page, and no page is ever shared by two frames. A retired page
	/// is reused once releaseCompleted() sees the GPU has passed its value.
	///
	/// The memory is write-combined: write to it (memcpy), never read it back.
	class ConstantAllocator {
	public:
		/// The size of one page: 1 MiB.
		static constexpr std::uint64_t kPageSize = 1024 * 1024;

		/// The alignment D3D12 requires of a constant buffer's GPU address: 256 bytes.
		static constexpr std::uint32_t kAlignment = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;

		/// The largest constant buffer D3D12 reads: 4096 vectors of 16 bytes, 64 KiB.
		static constexpr std::uint32_t kMaxAllocation = D3D12_REQ_CONSTANT_BUFFER_ELEMENT_COUNT * 16;

		/// Some memory for one frame: the same bytes seen by the CPU and by the GPU.
		struct Allocation {
			std::byte* cpu{nullptr};				///< where to write, kAlignment-aligned
			D3D12_GPU_VIRTUAL_ADDRESS gpu{0};		///< what a root CBV takes
			std::uint32_t size{0};					///< the size asked for, rounded up to kAlignment
			ID3D12Resource* resource{nullptr};		///< the page it is in: a copy command takes a resource...
			std::uint64_t offset{0};				///< ...and where the memory starts in it
		};

		/// Keeps the device to create pages with; creates no page yet. device must outlive the
		/// allocator.
		explicit ConstantAllocator(ID3D12Device* device) noexcept;

		ConstantAllocator(const ConstantAllocator&) = delete;
		ConstantAllocator& operator=(const ConstantAllocator&) = delete;

		/// size bytes for the current frame, rounded up to kAlignment. Takes a free page, or creates
		/// one, when the current page has no room left. Returns nothing, and logs an error in
		/// category Renderer, if size is 0 or above kMaxAllocation, or if a page cannot be created.
		[[nodiscard]] std::optional<Allocation> allocate(std::uint32_t size);

		/// End of a frame: the pages it used wait for fenceValue, the value signalled after its work.
		void retire(std::uint64_t fenceValue);

		/// The retired pages whose fence value is at most completedValue, the fence's completed
		/// value, become free for later frames.
		void releaseCompleted(std::uint64_t completedValue);

		/// How many pages were created in all: used, waiting or free. For the tests.
		[[nodiscard]] std::size_t pageCount() const noexcept;

	private:
		struct Page {
			Microsoft::WRL::ComPtr<ID3D12Resource> resource;
			std::byte* cpu{nullptr};				// mapped once, at creation
			D3D12_GPU_VIRTUAL_ADDRESS gpu{0};
			std::uint64_t fenceValue{0};			// set by retire()
		};

		// A committed buffer of kPageSize bytes in an upload heap, mapped. Nothing on failure,
		// after logging why.
		std::optional<Page> createPage();

		ID3D12Device* _device{nullptr};
		std::vector<Page> _frame;		// the pages of the current frame; the last one is the current page
		std::uint64_t _offset{0};		// where the next allocation starts in the current page
		std::vector<Page> _retired;		// waiting for their fence value
		std::vector<Page> _free;		// ready for another frame
	};
}
