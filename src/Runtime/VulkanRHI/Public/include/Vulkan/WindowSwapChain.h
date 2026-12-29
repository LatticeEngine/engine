#pragma once

/// @file
/// The rhi::SwapChain of Vulkan (ADR-0027, sections 5 and 7).

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "RHI/Device.h"
#include "RHI/SwapChain.h"
#include "Vulkan/CommandList.h"
#include "Vulkan/Surface.h"
#include "Vulkan/SwapChain.h"

namespace lattice::vulkan {
	class Device;

	/// What the engine shows in a window. A vulkan::SwapChain has the images of one size only: this class makes another one
	/// when the window changes, and takes the images one after the other.
	///
	/// Two binary semaphores go with each image, because the screen and the GPU work on their own: the screen turns
	/// "available" on when it no longer shows the image, the GPU turns "finished" on when it is drawn.
	class WindowSwapChain final : public rhi::SwapChain {
	public:
		/// Makes the images of a window, and takes the first. device must live longer than this object.
		/// Returns nullptr if it cannot; the reason is in the log.
		[[nodiscard]] static std::unique_ptr<WindowSwapChain> create(Device& device, HWND window);
		/// Waits for the GPU, then destroys the images.
		~WindowSwapChain() override;

		/// Shows the current image, then takes the next one: it waits for the screen if it still has them all. If the window
		/// changed its size meanwhile, makes the images again.
		void present() override;
		/// Makes the images again. Their size is the one of the window, whatever is asked: Vulkan accepts no other on Windows.
		void resize(std::uint32_t width, std::uint32_t height) override;
		[[nodiscard]] std::uint32_t width() const noexcept override { return _size.width; }
		[[nodiscard]] std::uint32_t height() const noexcept override { return _size.height; }
		[[nodiscard]] rhi::Format format() const noexcept override { return _format; }
		/// Null while there is no image: the window is minimised, or something failed.
		[[nodiscard]] rhi::TextureHandle currentBackBuffer() const noexcept override;

	private:
		explicit WindowSwapChain(Device& device) : _device(device) {}

		/// Destroys the images and makes them at the size of the window, then takes the first. false if there is none.
		bool rebuild();
		/// Waits for the GPU, then destroys the images and what goes with them.
		void release();
		/// Takes the next image. false if there is none.
		bool acquire();
		/// An image is born in the layout UNDEFINED, but the engine expects ResourceState::Present: changes it.
		void prepareImage();

		struct Available {
			VkSemaphore semaphore{ VK_NULL_HANDLE };
			std::uint64_t value{ 0 };	// the list of the graphics queue after which it can be used again
		};

		struct Image {
			rhi::TextureHandle texture;					// what the engine knows of it
			VkSemaphore finished{ VK_NULL_HANDLE };		// the screen keeps it as long as the image
			bool prepared{ false };						// prepareImage() was done
		};

		Device& _device;
		std::unique_ptr<Surface> _surface;
		std::unique_ptr<vulkan::SwapChain> _swapChain;	// null while the window is minimised
		std::vector<Image> _images;						// in the order of _swapChain
		// One more than the frames in flight: the one of the next image is never in use.
		std::array<Available, rhi::kFramesInFlight + 1> _available;
		std::unique_ptr<CommandList> _preparation;		// for prepareImage()
		std::uint64_t _preparationValue{ 0 };			// its number on the graphics queue
		VkExtent2D _size{};
		rhi::Format _format{ rhi::Format::Unknown };
		std::uint32_t _next{ 0 };		// which one of _available the current image uses
		std::uint32_t _image{ 0 };		// which one of _images is the current one
		bool _hasImage{ false };		// false: _image means nothing
	};
}
