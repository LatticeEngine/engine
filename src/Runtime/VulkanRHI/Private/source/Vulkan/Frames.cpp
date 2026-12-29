#include "Vulkan/Frames.h"

#include "Logging/Logger.h"

namespace lattice::vulkan {
	namespace {
		/// Binary: a light, red or green, between the GPU and the screen. Timeline: a counter that goes up, which the
		/// program can wait for too, as a fence of D3D12. Both begin at red, or 0.
		bool createSemaphore(const Functions& functions, VkDevice device, VkSemaphoreType type, VkSemaphore& semaphore)
		{
			VkSemaphoreTypeCreateInfo typeInfo{ VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO };
			typeInfo.semaphoreType = type;
			VkSemaphoreCreateInfo info{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
			info.pNext = &typeInfo;
			const VkResult result = functions.vkCreateSemaphore(device, &info, nullptr, &semaphore);
			if (result != VK_SUCCESS) {
				LATTICE_LOG_ERROR(Renderer, "Could not create a Vulkan semaphore (VkResult {})", static_cast<int>(result));
				return false;
			}

			return true;
		}
	}

	std::unique_ptr<Frames> Frames::create(const Instance& instance, const PhysicalDevice& card, const LogicalDevice& device, const SwapChain& swapChain)
	{
		std::unique_ptr<Frames> frames(new Frames());
		frames->_functions = instance.functions();
		frames->_device = device.handle();
		frames->_swapChain = swapChain.handle();
		frames->_queue = device.graphicsQueue();

		if (!createSemaphore(frames->_functions, frames->_device, VK_SEMAPHORE_TYPE_TIMELINE, frames->_timeline))
			return nullptr;

		for (Frame& frame : frames->_frames)
		{
			frame.list = CommandList::create(instance, device, card.families.graphics);
			if (!frame.list)
				return nullptr;

			if (!createSemaphore(frames->_functions, frames->_device, VK_SEMAPHORE_TYPE_BINARY, frame.available))
				return nullptr;
		}

		frames->_finished.resize(swapChain.images().size(), VK_NULL_HANDLE);
		for (VkSemaphore& semaphore : frames->_finished)
		{
			if (!createSemaphore(frames->_functions, frames->_device, VK_SEMAPHORE_TYPE_BINARY, semaphore))
				return nullptr;
		}

		return frames;
	}

	Frames::~Frames()
	{
		if (_device == VK_NULL_HANDLE)
			return;

		_functions.vkDeviceWaitIdle(_device);	// the GPU may still use them

		for (Frame& frame : _frames)
			_functions.vkDestroySemaphore(_device, frame.available, nullptr);
		for (VkSemaphore semaphore : _finished)
			_functions.vkDestroySemaphore(_device, semaphore, nullptr);

		_functions.vkDestroySemaphore(_device, _timeline, nullptr);
	}

	CommandList* Frames::begin()
	{
		Frame& frame = _frames[_current];

		// The GPU may still read the list of this frame. The first time, value is 0: nothing to wait for.
		VkSemaphoreWaitInfo wait{ VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO };
		wait.semaphoreCount = 1;
		wait.pSemaphores = &_timeline;
		wait.pValues = &frame.value;
		VkResult result = _functions.vkWaitSemaphores(_device, &wait, UINT64_MAX);
		if (result != VK_SUCCESS)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not wait for a frame of the GPU (VkResult {})", static_cast<int>(result));
			return nullptr;
		}

		result = _functions.vkAcquireNextImageKHR(_device, _swapChain, UINT64_MAX, frame.available, VK_NULL_HANDLE, &_image);
		if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
		{
			// Out of date: the window changed its size. That is normal, and the swap chain must be made again.
			if (result != VK_ERROR_OUT_OF_DATE_KHR)
				LATTICE_LOG_ERROR(Renderer, "Could not get an image of the Vulkan swap chain (VkResult {})", static_cast<int>(result));
			return nullptr;
		}

		frame.list->begin();
		return frame.list.get();
	}

	void Frames::end()
	{
		Frame& frame = _frames[_current];
		frame.list->end();
		const std::uint64_t number = _count + 1;

		// The GPU waits for the image before it writes colours.
		VkSemaphoreSubmitInfo wait{ VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
		wait.semaphore = frame.available;
		wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

		// Then it tells that it has finished: to the screen, and to the program.
		VkSemaphoreSubmitInfo signals[2]{};
		signals[0].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
		signals[0].semaphore = _finished[_image];
		signals[0].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
		signals[1].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
		signals[1].semaphore = _timeline;
		signals[1].value = number;	// a counter: up to where
		signals[1].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

		VkCommandBufferSubmitInfo commands{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO };
		commands.commandBuffer = frame.list->handle();

		VkSubmitInfo2 submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
		submit.waitSemaphoreInfoCount = 1;
		submit.pWaitSemaphoreInfos = &wait;
		submit.commandBufferInfoCount = 1;
		submit.pCommandBufferInfos = &commands;
		submit.signalSemaphoreInfoCount = 2;
		submit.pSignalSemaphoreInfos = signals;
		const VkResult sent = _functions.vkQueueSubmit2(_queue, 1, &submit, VK_NULL_HANDLE);
		if (sent != VK_SUCCESS) 
		{
			LATTICE_LOG_ERROR(Renderer, "Could not send a frame to the GPU (VkResult {})", static_cast<int>(sent));
			return;
		}
		// Only now: nobody must wait for a number that the GPU never got.
		_count = number;
		frame.value = number;

		VkPresentInfoKHR present{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
		present.waitSemaphoreCount = 1;
		present.pWaitSemaphores = &_finished[_image];
		present.swapchainCount = 1;
		present.pSwapchains = &_swapChain;
		present.pImageIndices = &_image;
		const VkResult shown = _functions.vkQueuePresentKHR(_queue, &present);
		// As in begin(), a window that changed its size is not an error: the next begin() will say it.
		if (shown != VK_SUCCESS && shown != VK_SUBOPTIMAL_KHR && shown != VK_ERROR_OUT_OF_DATE_KHR) 
		{
			LATTICE_LOG_ERROR(Renderer, "Could not show a frame (VkResult {})", static_cast<int>(shown));
		}

		_current = (_current + 1) % rhi::kFramesInFlight;	// 0, 1, 0, 1...
	}
}