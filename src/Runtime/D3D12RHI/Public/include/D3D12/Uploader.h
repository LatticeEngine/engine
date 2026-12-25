#pragma once

/// @file
/// Uploader: the copies from the CPU to video memory, grouped and sent before the next draws
/// (ADR-0020, section 1).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/Texture.h"

namespace lattice::d3d12 {
	/// Records the copies that fill new resources, in a command list of its own.
	///
	/// The CPU cannot write a default heap: the data goes into a staging buffer, in an upload heap,
	/// then the GPU copies it. The copies wait in the current batch until the device asks for them
	/// with close(), and sends them. retire() then tags the batch with the fence value that follows:
	/// its staging buffers are released, and its memory reused, once releaseCompleted() sees the GPU
	/// has passed that value. The CPU never waits.
	class Uploader {
	public:
		/// Keeps the device to create objects with; creates none yet. device must outlive the
		/// uploader.
		explicit Uploader(ID3D12Device* device) noexcept;

		Uploader(const Uploader&) = delete;
		Uploader& operator=(const Uploader&) = delete;

		/// Records the copy of size bytes of data into buffer, offset bytes from its start. It must be in a
		/// default heap and in the COMMON state, and large enough. data can be reused right after the call; buffer must live
		/// until the copy is done. false on failure, after logging why: nothing is recorded.
		[[nodiscard]] bool upload(ID3D12Resource& buffer, const void* data, std::uint64_t size, std::uint64_t offset = 0);

		/// Records the copy of levels into texture, one per mipmap it has, then its move to the state
		/// shaders read. texture must be in a default heap and in the COPY_DEST state, with a format of
		/// 4 bytes per pixel. The rest is as for a buffer.
		[[nodiscard]] bool upload(ID3D12Resource& texture, std::span<const rhi::TextureLevel> levels);

		/// Closes the current batch and gives its command list, to send at once; nullptr if there is
		/// nothing to copy. retire() must follow.
		[[nodiscard]] ID3D12CommandList* close();
		/// The batch that close() gave waits for fenceValue, the value signalled after its work.
		void retire(std::uint64_t fenceValue);
		/// Releases the staging buffers of the batches whose fence value is at most completedValue.
		void releaseCompleted(std::uint64_t completedValue);

		/// How many batches wait for the GPU. For the tests.
		[[nodiscard]] std::size_t retiredCount() const noexcept;
		/// How many command allocators exist in all: used, waiting or free. For the tests.
		[[nodiscard]] std::size_t allocatorCount() const noexcept;

	private:
		// Copies sent together, and what must live until the GPU has made them.
		struct Batch {
			Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;		// the memory of the commands
			std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> staging;	// one buffer per copy
			std::uint64_t fenceValue{ 0 };									// set by retire()
		};

		// Opens a batch, with the command list ready to record, unless one is open already. false on
		// failure, after logging why.
		bool open();
		// A buffer in an upload heap, with mapped set to its memory, to write into. Null on failure,
		// after logging why.
		Microsoft::WRL::ComPtr<ID3D12Resource> createStaging(std::uint64_t size, std::byte*& mapped);

		ID3D12Device* _device{ nullptr };
		std::optional<Batch> _current;		// being recorded; empty when there is nothing to copy
		std::vector<Batch> _retired;		// sent, waiting for their fence value
		std::vector<Microsoft::WRL::ComPtr<ID3D12CommandAllocator>> _free;	// ready for another batch
		// One is enough: it can be reset as soon as it is sent. After the allocators: destroyed first.
		Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> _list;
	};
}
