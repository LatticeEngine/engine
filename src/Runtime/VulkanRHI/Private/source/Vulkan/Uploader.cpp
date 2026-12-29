#include "Vulkan/Uploader.h"

#include <cstring>
#include <utility>

#include "Vulkan/ImageBarrier.h"

namespace lattice::vulkan {
	namespace {
		/// Makes what comes after wait for the copies already recorded, and see what they wrote.
		void barrierAfterCopies(const Functions& functions, VkCommandBuffer commands, VkPipelineStageFlags2 stages, VkAccessFlags2 accesses)
		{
			VkMemoryBarrier2 barrier{ VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
			barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
			barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
			barrier.dstStageMask = stages;
			barrier.dstAccessMask = accesses;
			VkDependencyInfo info{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
			info.memoryBarrierCount = 1;
			info.pMemoryBarriers = &barrier;
			functions.vkCmdPipelineBarrier2(commands, &info);
		}
	}

	Uploader::~Uploader()
	{
		if (_current)
			destroyStaging(*_current);
		for (const Batch& batch : _retired)
			destroyStaging(batch);
	}

	bool Uploader::upload(VkBuffer buffer, const void* data, std::uint64_t size, std::uint64_t offset)
	{
		const std::optional<Buffer> staging = makeBuffer(_instance, _card, _device, _memory, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload);
		if (!staging)
			return false;
		if (!open()) {
			destroyBuffer(_instance, _device, _memory, *staging);
			return false;
		}
		std::memcpy(staging->allocation.mapped, data, static_cast<std::size_t>(size));

		// Vulkan can make two copies at once, or in any order. That is what we want, unless they write the same buffer.
		const Functions& functions = _instance.functions();
		const VkCommandBuffer commands = _current->list->handle();
		if (!_written.insert(buffer).second) {
			barrierAfterCopies(functions, commands, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
			_written = { buffer };	// the barrier is for all the copies before it
		}

		const VkBufferCopy region{ 0, offset, size };
		functions.vkCmdCopyBuffer(commands, staging->buffer, buffer, 1, &region);
		_current->staging.push_back(*staging);
		return true;
	}

	bool Uploader::upload(VkImage image, rhi::Format format, VkExtent2D size, std::span<const rhi::TextureLevel> levels)
	{
		// One staging buffer for all the levels, one after the other.
		const std::vector<LevelLayout> layouts = levelLayoutsOf(format, size, static_cast<std::uint32_t>(levels.size()));
		const LevelLayout& last = layouts.back();
		const std::uint64_t total = last.offset + std::uint64_t{ last.rowSize } * last.rowCount;
		const std::optional<Buffer> staging = makeBuffer(_instance, _card, _device, _memory, total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload);
		if (!staging)
			return false;
		if (!open()) {
			destroyBuffer(_instance, _device, _memory, *staging);
			return false;
		}

		std::vector<VkBufferImageCopy> regions(levels.size());
		for (std::size_t level = 0; level < levels.size(); ++level) {
			// Row by row: those of the caller can have something between them.
			const LevelLayout& layout = layouts[level];
			const std::size_t sourcePitch = levels[level].rowPitch != 0 ? levels[level].rowPitch : layout.rowSize;
			const std::byte* const source = static_cast<const std::byte*>(levels[level].data);
			std::byte* const destination = static_cast<std::byte*>(staging->allocation.mapped) + layout.offset;
			for (std::size_t row = 0; row < layout.rowCount; ++row)
				std::memcpy(destination + row * layout.rowSize, source + row * sourcePitch, layout.rowSize);

			// The size is in pixels, also for a compressed format. The rest stays 0: nothing between the rows, from the first pixel.
			regions[level].bufferOffset = layout.offset;
			regions[level].imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, static_cast<std::uint32_t>(level), 0, 1 };
			regions[level].imageExtent = { layout.width, layout.height, 1 };
		}

		// UNDEFINED lets Vulkan throw away what the image holds: nothing yet. It must not wait, but the copy waits for the change.
		const Functions& functions = _instance.functions();
		const VkCommandBuffer commands = _current->list->handle();
		const ImageUse created{ VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE };
		const ImageUse copied{ VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT };
		const ImageUse read{ VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT };
		imageBarrier(functions, commands, image, VK_IMAGE_ASPECT_COLOR_BIT, created, copied);
		functions.vkCmdCopyBufferToImage(commands, staging->buffer, image, copied.layout, static_cast<std::uint32_t>(regions.size()), regions.data());
		imageBarrier(functions, commands, image, VK_IMAGE_ASPECT_COLOR_BIT, copied, read);
		_current->staging.push_back(*staging);
		return true;
	}

	bool Uploader::prepare(VkImage image, VkImageAspectFlags aspect, VkImageLayout layout)
	{
		if (!open())
			return false;
		// Nothing to wait for: nobody has used it. Everything after waits, whatever it does with the image.
		imageBarrier(_instance.functions(), _current->list->handle(), image, aspect,
			{ VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE },
			{ layout, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT });
		return true;
	}

	VkCommandBuffer Uploader::close()
	{
		if (!_current)
			return VK_NULL_HANDLE;

		// Whatever the next lists do with these buffers.
		barrierAfterCopies(_instance.functions(), _current->list->handle(), VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
			VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
		_written.clear();
		_current->list->end();
		return _current->list->handle();
	}

	void Uploader::retire(std::uint64_t list)
	{
		if (!_current)
			return;
		_current->value = list;
		_retired.push_back(std::move(*_current));
		_current.reset();
	}

	void Uploader::releaseCompleted(std::uint64_t completed)
	{
		std::erase_if(_retired, [&](Batch& batch) {
			if (batch.value > completed)
				return false;
			destroyStaging(batch);
			_free.push_back(std::move(batch.list));
			return true;
		});
	}

	bool Uploader::open()
	{
		if (_current)
			return true;

		// A list the GPU is done with, or a new one.
		Batch batch;
		if (!_free.empty()) {
			batch.list = std::move(_free.back());
			_free.pop_back();
		}
		else {
			batch.list = CommandList::create(_instance, _device, _card.families.graphics);
			if (!batch.list)
				return false;
		}
		batch.list->begin();
		_current = std::move(batch);
		return true;
	}

	void Uploader::destroyStaging(const Batch& batch)
	{
		for (const Buffer& staging : batch.staging)
			destroyBuffer(_instance, _device, _memory, staging);
	}
}
