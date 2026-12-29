#include "Vulkan/Queue.h"

#include "Logging/Logger.h"

namespace lattice::vulkan {
	std::unique_ptr<Queue> Queue::create(const Instance& instance, const LogicalDevice& device, VkQueue queue)
	{
		std::unique_ptr<Queue> created(new Queue());
		created->_functions = instance.functions();
		created->_device = device.handle();
		created->_queue = queue;

		VkSemaphoreTypeCreateInfo type{ VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO };
		type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;	// a counter, which starts at 0
		VkSemaphoreCreateInfo info{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
		info.pNext = &type;
		const VkResult result = created->_functions.vkCreateSemaphore(created->_device, &info, nullptr, &created->_timeline);
		if (result != VK_SUCCESS) 
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the counter of a Vulkan queue (VkResult {})", static_cast<int>(result));
			return nullptr;
		}
		return created;
	}

	Queue::~Queue()
	{
		if (_timeline != VK_NULL_HANDLE) 
		{
			_functions.vkDestroySemaphore(_device, _timeline, nullptr);
		}
	}

	std::uint64_t Queue::execute(VkCommandBuffer list)
	{
		return send(list, VK_NULL_HANDLE);
	}

	std::uint64_t Queue::signalImage(VkSemaphore finished)
	{
		return send(VK_NULL_HANDLE, finished);
	}

	std::uint64_t Queue::flush()
	{
		return send(VK_NULL_HANDLE, VK_NULL_HANDLE);
	}

	std::uint64_t Queue::send(VkCommandBuffer list, VkSemaphore finished)
	{
		const std::uint64_t number = _last + 1;

		// The GPU moves the counter to this number once the list is done.
		VkSemaphoreSubmitInfo signals[2]{};
		signals[0].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
		signals[0].semaphore = _timeline;
		signals[0].value = number;
		signals[0].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
		signals[1].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
		signals[1].semaphore = finished;
		signals[1].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

		VkCommandBufferSubmitInfo commands{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO };
		commands.commandBuffer = list;

		VkSubmitInfo2 submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
		submit.waitSemaphoreInfoCount = static_cast<std::uint32_t>(_waits.size());
		submit.pWaitSemaphoreInfos = _waits.data();
		submit.commandBufferInfoCount = list != VK_NULL_HANDLE ? 1 : 0;
		submit.pCommandBufferInfos = &commands;
		submit.signalSemaphoreInfoCount = finished != VK_NULL_HANDLE ? 2 : 1;
		submit.pSignalSemaphoreInfos = signals;
		const VkResult result = _functions.vkQueueSubmit2(_queue, 1, &submit, VK_NULL_HANDLE);
		_waits.clear();	// they were for this list only

		if (result != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not send a command list to the GPU (VkResult {})", static_cast<int>(result));
			return 0;
		}
		// Only now: nobody must wait for a number that the GPU never got.
		_last = number;
		return number;
	}

	std::uint64_t Queue::completedList() const
	{
		std::uint64_t value = 0;
		const VkResult result = _functions.vkGetSemaphoreCounterValue(_device, _timeline, &value);
		if (result != VK_SUCCESS) 
		{
			LATTICE_LOG_ERROR(Renderer, "Could not read what the GPU has finished (VkResult {})", static_cast<int>(result));
			return 0;
		}
		return value;
	}

	void Queue::wait(std::uint64_t list) const
	{
		VkSemaphoreWaitInfo info{ VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO };
		info.semaphoreCount = 1;
		info.pSemaphores = &_timeline;
		info.pValues = &list;
		const VkResult result = _functions.vkWaitSemaphores(_device, &info, UINT64_MAX);
		if (result != VK_SUCCESS) 
		{
			LATTICE_LOG_ERROR(Renderer, "Could not wait for a command list, the GPU is not waited for (VkResult {})", static_cast<int>(result));
		}
	}

	void Queue::waitForList(const Queue& other, std::uint64_t list)
	{
		VkSemaphoreSubmitInfo wait{ VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
		wait.semaphore = other._timeline;
		wait.value = list;
		wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;	// nothing of the next list starts before
		_waits.push_back(wait);
	}

	void Queue::waitForImage(VkSemaphore available)
	{
		VkSemaphoreSubmitInfo wait{ VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
		wait.semaphore = available;
		wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;	// all the rest can start before
		_waits.push_back(wait);
	}
}
