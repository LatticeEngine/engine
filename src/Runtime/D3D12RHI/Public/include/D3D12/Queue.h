#pragma once

/// @file
/// A queue of the GPU, and where the GPU is in the work sent to it (ADR-0022, section 7).

#include <cstdint>

#include <d3d12.h>
#include <wrl/client.h>

namespace lattice::d3d12 {
	/// A D3D12 command queue with two fences, for two different questions:
	/// - the one of the frames says when what a frame used can be released. It moves once per frame,
	///   after all its lists: a list sent in the middle of a frame says nothing about the next ones,
	///   which may use the same resources;
	/// - the one of the lists says when one list is done, for another queue to wait for it.
	///
	/// Empty until create().
	class Queue {
	public:
		/// Creates the queue and its fences. false on failure; the reason is in the log.
		/// @param type DIRECT for the graphics queue, COMPUTE for the other.
		/// @param name Shown by the debug layer.
		[[nodiscard]] bool create(ID3D12Device& device, D3D12_COMMAND_LIST_TYPE type, const wchar_t* name);
		/// Whether create() succeeded. The other methods need it.
		[[nodiscard]] bool isCreated() const noexcept;
		/// The D3D12 queue, which the swap chain presents on.
		[[nodiscard]] ID3D12CommandQueue& native() const noexcept;

		/// Sends a closed list to the GPU.
		/// @return Its number on this queue: 1 for the first, one more each time. 0 if the GPU cannot
		/// say when it is done; the reason is in the log.
		std::uint64_t execute(ID3D12CommandList& list);

		/// The number of the last list sent; 0: none.
		[[nodiscard]] std::uint64_t lastList() const noexcept;
		/// The lists sent next start once the GPU has finished a list of another queue. The GPU waits, not
		/// the CPU.
		/// @param list Its number, as execute() of other gave it: never more than other.lastList(), or this
		/// queue could stop for ever.
		void waitForList(const Queue& other, std::uint64_t list);

		/// Marks the end of a frame, after all the lists sent so far. frame must be higher each time.
		/// false on failure, which is logged: the frame must then not be waited for, it would never end.
		[[nodiscard]] bool endFrame(std::uint64_t frame);
		/// The last frame the GPU has finished on this queue; 0: none.
		[[nodiscard]] std::uint64_t completedFrame() const;
		/// Blocks until the GPU has finished the frame: at once if it already has.
		void waitForFrame(std::uint64_t frame) const;

	private:
		Microsoft::WRL::ComPtr<ID3D12CommandQueue> _queue;
		Microsoft::WRL::ComPtr<ID3D12Fence> _frameFence;	// set by endFrame()
		Microsoft::WRL::ComPtr<ID3D12Fence> _syncFence;		// set by execute()
		std::uint64_t _syncValue{ 0 };						// the last number execute() gave
	};
}
