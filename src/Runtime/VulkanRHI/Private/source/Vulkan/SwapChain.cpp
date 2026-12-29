#include "Vulkan/SwapChain.h"

#include <vector>

#include "Logging/Logger.h"

namespace lattice::vulkan {
	std::optional<SwapChainSettings> chooseSwapChainSettings(const Instance& instance, const PhysicalDevice& card, const Surface& surface)
	{
		const Functions& functions = instance.functions();
		SwapChainSettings settings;

		VkSurfaceCapabilitiesKHR capabilities{};
		const VkResult result = functions.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(card.handle, surface.handle(), &capabilities);
		if (result != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not read what the window accepts from Vulkan (VkResult {})", static_cast<int>(result));
			return std::nullopt;
		}

		// On Windows, always the size of the window: Vulkan accepts no other.
		settings.size = capabilities.currentExtent;

		// One more than the least: the system can keep the others, and we would wait for it. A maximum of 0 is no maximum.
		settings.imageCount = capabilities.minImageCount + 1;
		if (capabilities.maxImageCount != 0 && settings.imageCount > capabilities.maxImageCount) {
			settings.imageCount = capabilities.maxImageCount;
		}

		// We draw into them, which every driver accepts, and readTexture copies them, which one could refuse.
		settings.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT);

		std::uint32_t count = 0;
		functions.vkGetPhysicalDeviceSurfaceFormatsKHR(card.handle, surface.handle(), &count, nullptr);	// how many
		std::vector<VkSurfaceFormatKHR> formats(count);
		functions.vkGetPhysicalDeviceSurfaceFormatsKHR(card.handle, surface.handle(), &count, formats.data());	// then which ones

		// The format of the D3D12 swap chain first; the same with red and blue exchanged for the drivers that only have it.
		for (const VkFormat wanted : { VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_SRGB }) {
			for (const VkSurfaceFormatKHR& format : formats) {
				if (format.format == wanted && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
					settings.format = format;
					return settings;
				}
			}
		}

		LATTICE_LOG_ERROR(Renderer, "The window accepts none of the formats of the engine, among {}", formats.size());
		return std::nullopt;
	}

	std::unique_ptr<SwapChain> SwapChain::create(const Instance& instance, const PhysicalDevice& card, const LogicalDevice& device, const Surface& surface)
	{
		const std::optional<SwapChainSettings> settings = chooseSwapChainSettings(instance, card, surface);
		if (!settings || settings->size.width == 0 || settings->size.height == 0) {
			return nullptr;	// it logged why, or the window is minimised
		}

		std::unique_ptr<SwapChain> swapChain(new SwapChain());
		swapChain->_functions = instance.functions();
		swapChain->_device = device.handle();
		swapChain->_settings = *settings;
		const Functions& functions = swapChain->_functions;

		VkSwapchainCreateInfoKHR info{ VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
		info.surface = surface.handle();
		info.minImageCount = settings->imageCount;
		info.imageFormat = settings->format.format;
		info.imageColorSpace = settings->format.colorSpace;
		info.imageExtent = settings->size;
		info.imageArrayLayers = 1;
		info.imageUsage = settings->usage;
		info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;			// only the graphics queue does
		info.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;	// no rotation: that is for phones
		info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;	// what is behind the window does not show through
		info.presentMode = VK_PRESENT_MODE_FIFO_KHR;				// vsync
		info.clipped = VK_TRUE;										// no need for the pixels hidden by another window
		const VkResult result = functions.vkCreateSwapchainKHR(swapChain->_device, &info, nullptr, &swapChain->_swapChain);
		if (result != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not create the Vulkan swap chain (VkResult {})", static_cast<int>(result));
			return nullptr;
		}

		// Vulkan created the images: we only ask for them.
		std::uint32_t count = 0;
		functions.vkGetSwapchainImagesKHR(swapChain->_device, swapChain->_swapChain, &count, nullptr);	// how many
		swapChain->_images.resize(count);
		const VkResult listed = functions.vkGetSwapchainImagesKHR(swapChain->_device, swapChain->_swapChain, &count, swapChain->_images.data());	// then which ones
		if (listed != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not get the images of the Vulkan swap chain (VkResult {})", static_cast<int>(listed));
			return nullptr;
		}

		for (VkImage image : swapChain->_images) {
			VkImageViewCreateInfo viewInfo{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
			viewInfo.image = image;
			viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
			viewInfo.format = settings->format.format;
			viewInfo.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };	// its colours: one mip from mip 0, one layer from layer 0

			VkImageView view = VK_NULL_HANDLE;
			const VkResult viewed = functions.vkCreateImageView(swapChain->_device, &viewInfo, nullptr, &view);
			if (viewed != VK_SUCCESS) {
				LATTICE_LOG_ERROR(Renderer, "Could not create the view of a swap chain image (VkResult {})", static_cast<int>(viewed));
				return nullptr;	// the destructor of swapChain destroys the views already made
			}
			swapChain->_views.push_back(view);
		}

		return swapChain;
	}

	SwapChain::~SwapChain()
	{
		// In the reverse order of their creation. Not the images: they go with the swap chain.
		for (VkImageView view : _views) {
			_functions.vkDestroyImageView(_device, view, nullptr);
		}
		if (_swapChain != VK_NULL_HANDLE) {
			_functions.vkDestroySwapchainKHR(_device, _swapChain, nullptr);
		}
	}
}
