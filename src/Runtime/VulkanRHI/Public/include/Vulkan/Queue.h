#pragma once

/// @file
/// A queue of the graphics card, and the counter that says what it has finished (ADR-0027, section 7).

#include <cstdint>
#include <memory>
#include <vector>

#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"

namespace lattice::vulkan {
	/// Where command lists are sent. Each one gets a number, from 1, and the GPU moves a counter to this number once it has
	/// finished the list: a timeline semaphore, which does here what the fences of a D3D12 queue do.
	class Queue {
	public:
		/// Adds its counter to a queue of the device (LogicalDevice::graphicsQueue or computeQueue).
		/// Returns nullptr if it cannot; the reason is in the log.
		[[nodiscard]] static std::unique_ptr<Queue> create(const Instance& instance, const LogicalDevice& device, VkQueue queue);
		/// Destroys the counter. The GPU must have finished every list, and the device must still be there.
		~Queue();
		// Not copied: two objects would destroy the same counter.
		Queue(const Queue&) = delete;
		Queue& operator=(const Queue&) = delete;

		/// Sends a closed list to the GPU. It runs after those sent before.
		/// @return Its number: 1 for the first, one more each time. 0 if it was not sent; the reason is in the log.
		std::uint64_t execute(VkCommandBuffer list);
		/// The number of the last list sent; 0: none.
		[[nodiscard]] std::uint64_t lastList() const noexcept { return _last; }
		/// The number of the last list the GPU has finished; 0: none.
		[[nodiscard]] std::uint64_t completedList() const;
		/// Blocks the program until the GPU has finished a list: at once if it already has. Never more than lastList(), or
		/// it would wait for ever.
		void wait(std::uint64_t list) const;
		/// The next list sent starts once the GPU has finished a list of another queue. The GPU waits, not the program.
		/// @param list Its number on other: never more than other.lastList(), or this queue could stop for ever.
		void waitForList(const Queue& other, std::uint64_t list);

		/// The next list sent draws only once the screen has given an image back.
		/// @param available The semaphore given to vkAcquireNextImageKHR.
		void waitForImage(VkSemaphore available);
		/// Turns a semaphore on once the GPU has finished all the lists sent so far: the screen can show the image.
		/// @return A number, as execute(): it counts as an empty list.
		std::uint64_t signalImage(VkSemaphore finished);
		/// Sends an empty list, for what waitForList() and waitForImage() noted.
		/// @return Its number, as execute().
		std::uint64_t flush();

	private:
		// Empty: create() fills it. The destructor also runs when create() stops halfway.
		Queue() = default;

		/// Sends a list, and turns finished on after it. Each can be VK_NULL_HANDLE: nothing to run, nothing to turn on.
		std::uint64_t send(VkCommandBuffer list, VkSemaphore finished);

		Functions _functions;
		VkDevice _device{ VK_NULL_HANDLE };			// not ours
		VkQueue _queue{ VK_NULL_HANDLE };			// belongs to the device
		VkSemaphore _timeline{ VK_NULL_HANDLE };	// the counter
		std::uint64_t _last{ 0 };
		std::vector<VkSemaphoreSubmitInfo> _waits;	// what waitForList() and waitForImage() noted: Vulkan takes it with the next list
	};
}
