#pragma once

/// @file
/// The copies from the program to the memory of the card (ADR-0020, section 1).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <unordered_set>
#include <vector>

#include "Vulkan/Buffer.h"
#include "Vulkan/CommandList.h"
#include "Vulkan/Texture.h"

namespace lattice::vulkan {
	/// Fills the buffers and the textures that the program cannot write itself. The data goes into a staging buffer, which both see, then the
	/// GPU copies it. The copies wait in a command list, the current batch, until the device sends it: close(), then retire().
	/// The program never waits.
	class Uploader {
	public:
		/// Creates nothing yet. All of these must live longer than the uploader.
		Uploader(const Instance& instance, const PhysicalDevice& card, const LogicalDevice& device, MemoryAllocator& memory)
			: _instance(instance), _card(card), _device(device), _memory(memory) {}
		/// The GPU must have finished every batch.
		~Uploader();
		Uploader(const Uploader&) = delete;
		Uploader& operator=(const Uploader&) = delete;

		/// Records the copy of size bytes of data into buffer, offset bytes from its start. data can be reused right after the
		/// call; buffer must live until the copy is done. The copies are made in the order of the calls.
		/// Returns false if it cannot; the reason is in the log, and nothing is recorded.
		[[nodiscard]] bool upload(VkBuffer buffer, const void* data, std::uint64_t size, std::uint64_t offset = 0);

		/// Records the copy of all the levels of an image that has just been created, then makes it ready for shaders. levels can be
		/// reused right after the call; image must live until the copy is done.
		/// Returns false if it cannot; the reason is in the log, and nothing is recorded.
		/// @param size Of the first level, in pixels.
		/// @pre levels is not empty, and rhi::isValid() accepted it.
		[[nodiscard]] bool upload(VkImage image, rhi::Format format, VkExtent2D size, std::span<const rhi::TextureLevel> levels);
		/// Records the first layout of an image, which has none when it is created: what it is ready for. image must live until this
		/// is done. Returns false if it cannot; the reason is in the log.
		[[nodiscard]] bool prepare(VkImage image, VkImageAspectFlags aspect, VkImageLayout layout);

		/// Closes the current batch and gives its list, to send at once to the graphics queue. VK_NULL_HANDLE if there is
		/// nothing to copy. retire() must follow.
		[[nodiscard]] VkCommandBuffer close();
		/// The batch of close() waits for the GPU.
		/// @param list The number that Queue::execute gave it; 0 if it was not sent.
		void retire(std::uint64_t list);
		/// Destroys the staging buffers that the GPU has finished with.
		/// @param completed Queue::completedList of the graphics queue.
		void releaseCompleted(std::uint64_t completed);

		/// How many batches wait for the GPU. For the tests.
		[[nodiscard]] std::size_t retiredCount() const noexcept { return _retired.size(); }

	private:
		/// Copies sent together, and what must live until the GPU has made them.
		struct Batch {
			std::unique_ptr<CommandList> list;
			std::vector<Buffer> staging;	// one per copy
			std::uint64_t value{ 0 };		// set by retire()
		};

		/// Opens a batch, unless one is open already. false if it cannot, which is logged.
		bool open();
		void destroyStaging(const Batch& batch);

		const Instance& _instance;
		const PhysicalDevice& _card;
		const LogicalDevice& _device;
		MemoryAllocator& _memory;
		std::optional<Batch> _current;						// being recorded; empty when there is nothing to copy
		std::unordered_set<VkBuffer> _written;				// by the current batch, since its last barrier
		std::vector<Batch> _retired;						// sent, waiting for the GPU
		std::vector<std::unique_ptr<CommandList>> _free;	// ready for another batch
	};
}
