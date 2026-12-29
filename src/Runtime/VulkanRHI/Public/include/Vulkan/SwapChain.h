#pragma once

/// @file
/// The images shown in a window (ADR-0027, sections 5 and 7).

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "Vulkan/LogicalDevice.h"
#include "Vulkan/PhysicalDevice.h"
#include "Vulkan/Surface.h"

namespace lattice::vulkan {
	/// What to ask for when creating a swap chain. Unlike Direct3D, Vulkan accepts only what the window and the card allow.
	/// The present mode is not here: FIFO, which waits for the screen (vsync), is the only one that always exists.
	struct SwapChainSettings {
		std::uint32_t imageCount{ 0 };	///< Vulkan can create more
		VkSurfaceFormatKHR format{};		///< of the pixels, and how the screen reads their colours
		VkExtent2D size{};				///< that of the window, in pixels; 0 x 0 if it is minimised: no swap chain then
		VkImageUsageFlags usage{ VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT };	///< drawn into, and copied if the driver accepts
	};

	/// Reads what the window and the card allow, and chooses: one image more than the least, sRGB pixels as on D3D12
	/// (ADR-0020), the size of the window. To ask again when the window changes.
	/// Logs an error and returns nothing if there is no format for us.
	[[nodiscard]] std::optional<SwapChainSettings> chooseSwapChainSettings(const Instance& instance, const PhysicalDevice& card, const Surface& surface);

	/// The images of a window: one is on the screen while we draw in another.
	class SwapChain {
	public:
		/// Creates the images at the size of the window, and a view of each to draw into it.
		/// Returns nullptr if it cannot, and the reason is in the log; or if the window is minimised, without a message.
		[[nodiscard]] static std::unique_ptr<SwapChain> create(const Instance& instance, const PhysicalDevice& card, const LogicalDevice& device, const Surface& surface);
		/// Destroys them. The GPU must no longer use them; the device and the surface must still be there.
		~SwapChain();
		// Not copied: two objects would destroy the same swap chain.
		SwapChain(const SwapChain&) = delete;
		SwapChain& operator=(const SwapChain&) = delete;

		/// What Vulkan asks for in its functions. It stays the property of this object.
		[[nodiscard]] VkSwapchainKHR handle() const noexcept { return _swapChain; }
		/// What was asked for. There can be more images: see images().
		[[nodiscard]] const SwapChainSettings& settings() const noexcept { return _settings; }
		/// They belong to the swap chain: Vulkan creates and destroys them.
		[[nodiscard]] const std::vector<VkImage>& images() const noexcept { return _images; }
		/// The view of each image, in the same order: the render target views of D3D12.
		[[nodiscard]] const std::vector<VkImageView>& views() const noexcept { return _views; }

	private:
		// Empty: create() fills it. The destructor also runs when create() stops halfway.
		SwapChain() = default;

		Functions _functions;
		VkDevice _device{ VK_NULL_HANDLE };	// not ours: the images are destroyed with it
		VkSwapchainKHR _swapChain{ VK_NULL_HANDLE };
		SwapChainSettings _settings;
		std::vector<VkImage> _images;
		std::vector<VkImageView> _views;
	};
}