#include "Vulkan/Uploader.h"

#include <cstring>
#include <utility>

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
