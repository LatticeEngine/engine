#pragma once

/// @file
/// The frames of a window, and who waits for whom (ADR-0027, section 7).

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "RHI/Device.h"
#include "Vulkan/CommandList.h"
#include "Vulkan/SwapChain.h"

namespace lattice::vulkan {
	/// What each frame needs to be drawn and shown, while the GPU still works on the one before (ADR-0016, section 3).
	/// Three wait for each other: the GPU for the screen to give an image back, the screen for the GPU to finish it, and
	/// the program for the GPU to have read a command list before writing it again.
	class Frames {
	public:
		/// Prepares the frames of a swap chain. To make again with it.
		/// Returns nullptr if it cannot; the reason is in the log.
		[[nodiscard]] static std::unique_ptr<Frames> create(const Instance& instance, const PhysicalDevice& card, const LogicalDevice& device, const SwapChain& swapChain);
		/// Waits for the GPU, then destroys them. The device must still be there.
		~Frames();
		// Not copied: two objects would destroy the same semaphores.
		Frames(const Frames&) = delete;
		Frames& operator=(const Frames&) = delete;

		/// Begins a frame: waits until the GPU has finished the one before the last, takes an image, and opens its command
		/// list. Returns nullptr if there is no image, most often because the window changed: skip this frame, without end().
		[[nodiscard]] CommandList* begin();
		/// Sends the list, then shows the image at the next refresh of the screen. The list must have put the image in the
		/// layout PRESENT_SRC_KHR.
		void end();
		/// The image to draw into since begin(): its place in SwapChain::images() and views().
		[[nodiscard]] std::uint32_t image() const noexcept { return _image; }

	private:
		// Empty: create() fills it. The destructor also runs when create() stops halfway.
		Frames() = default;

		struct Frame {
			std::unique_ptr<CommandList> list;
			VkSemaphore available{ VK_NULL_HANDLE };	// green when the screen gives the image back
			std::uint64_t value{ 0 };	// what _timeline must reach before list is written again
		};

		Functions _functions;
		VkDevice _device{ VK_NULL_HANDLE };	// not ours
		std::array<Frame, rhi::kFramesInFlight> _frames;
		std::vector<VkSemaphore> _finished;	// one per image, green when it is drawn: the screen keeps it as long as the image
		VkSemaphore _timeline{ VK_NULL_HANDLE };	// the number of the last frame that the GPU has finished
		VkSwapchainKHR _swapChain{ VK_NULL_HANDLE };	// not ours
		VkQueue _queue{ VK_NULL_HANDLE };			// the graphics queue of the device
		std::uint32_t _current{ 0 };	// which one of _frames
		std::uint32_t _image{ 0 };	// which image of the swap chain
		std::uint64_t _count{ 0 };	// the number of the last frame sent
	};
}