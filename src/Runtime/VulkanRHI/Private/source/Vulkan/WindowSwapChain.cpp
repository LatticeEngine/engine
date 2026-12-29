#include "Vulkan/WindowSwapChain.h"

#include "Logging/Logger.h"
#include "Vulkan/Device.h"

namespace lattice::vulkan {
	namespace {
		/// chooseSwapChainSettings() only gives these two.
		rhi::Format toRhi(VkFormat format)
		{
			return format == VK_FORMAT_B8G8R8A8_SRGB ? rhi::Format::BGRA8UnormSrgb : rhi::Format::RGBA8UnormSrgb;
		}

		/// A light, red at first. VK_NULL_HANDLE if it fails, which is logged.
		VkSemaphore createSemaphore(const Functions& functions, VkDevice device)
		{
			VkSemaphore semaphore = VK_NULL_HANDLE;
			const VkSemaphoreCreateInfo info{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
			const VkResult result = functions.vkCreateSemaphore(device, &info, nullptr, &semaphore);
			if (result != VK_SUCCESS) {
				LATTICE_LOG_ERROR(Renderer, "Could not create a semaphore of the Vulkan swap chain (VkResult {})", static_cast<int>(result));
				return VK_NULL_HANDLE;
			}
			return semaphore;
		}
	}

	std::unique_ptr<WindowSwapChain> WindowSwapChain::create(Device& device, HWND window)
	{
		std::unique_ptr<WindowSwapChain> created(new WindowSwapChain(device));
		const Functions& functions = device.instance().functions();

		created->_surface = Surface::create(device.instance(), device.card(), window);
		if (!created->_surface)
			return nullptr;

		created->_preparation = CommandList::create(device.instance(), device.logicalDevice(), device.card().families.graphics);
		if (!created->_preparation)
			return nullptr;

		for (Available& available : created->_available) {
			available.semaphore = createSemaphore(functions, device.logicalDevice().handle());
			if (available.semaphore == VK_NULL_HANDLE)
				return nullptr;	// the destructor of created destroys the others
		}

		if (!created->rebuild()) {
			LATTICE_LOG_ERROR(Renderer, "The window has no image to draw into: is it minimised?");
			return nullptr;
		}
		return created;
	}

	WindowSwapChain::~WindowSwapChain()
	{
		release();
		for (const Available& available : _available) {
			if (available.semaphore != VK_NULL_HANDLE)
				_device.instance().functions().vkDestroySemaphore(_device.logicalDevice().handle(), available.semaphore, nullptr);
		}
		// The swap chain is gone: the members can go, the surface among them.
	}

	rhi::TextureHandle WindowSwapChain::currentBackBuffer() const noexcept
	{
		return _hasImage ? _images[_image].texture : rhi::TextureHandle{};
	}

	void WindowSwapChain::present()
	{
		if (!_hasImage) {
			rebuild();	// the window may be back
			return;
		}
		_hasImage = false;

		// Turns the light of the image on, after all the lists of the frame.
		const std::uint64_t value = _device.queue(rhi::QueueType::Graphics).signalImage(_images[_image].finished);
		if (value == 0)
			return;	// it logged why
		_available[_next].value = value;
		_next = (_next + 1) % static_cast<std::uint32_t>(_available.size());

		const VkSwapchainKHR swapChain = _swapChain->handle();
		VkPresentInfoKHR info{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
		info.waitSemaphoreCount = 1;
		info.pWaitSemaphores = &_images[_image].finished;	// the screen waits for it
		info.swapchainCount = 1;
		info.pSwapchains = &swapChain;
		info.pImageIndices = &_image;
		const VkResult result = _device.instance().functions().vkQueuePresentKHR(_device.logicalDevice().graphicsQueue(), &info);
		// SUBOPTIMAL: it is shown, but the images no longer fit the window. OUT_OF_DATE: acquire() will say it too.
		if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR && result != VK_ERROR_OUT_OF_DATE_KHR) {
			LATTICE_LOG_ERROR(Renderer, "Could not show a frame (VkResult {})", static_cast<int>(result));
			return;
		}

		// The next image now, so that currentBackBuffer() has nothing to do.
		if (result == VK_ERROR_OUT_OF_DATE_KHR || !acquire())
			rebuild();
	}

	void WindowSwapChain::resize(std::uint32_t width, std::uint32_t height)
	{
		if (width == 0 || height == 0 || (_hasImage && width == _size.width && height == _size.height))
			return;
		rebuild();
	}

	bool WindowSwapChain::rebuild()
	{
		release();

		_swapChain = vulkan::SwapChain::create(_device.instance(), _device.card(), _device.logicalDevice(), *_surface);
		if (!_swapChain)
			return false;	// it logged why, or the window is minimised: present() will try again
		_size = _swapChain->settings().size;
		_format = toRhi(_swapChain->settings().format.format);

		for (std::size_t i = 0; i < _swapChain->images().size(); ++i) {
			Image image;
			image.finished = createSemaphore(_device.instance().functions(), _device.logicalDevice().handle());
			if (image.finished == VK_NULL_HANDLE)
				return false;	// the next release() destroys what was made
			Texture texture{ _swapChain->images()[i], _swapChain->views()[i], _size, _format };
			texture.canBeCopied = (_swapChain->settings().usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
			image.texture = _device.addTexture(texture);
			_images.push_back(image);
		}
		return acquire();
	}

	void WindowSwapChain::release()
	{
		if (!_swapChain)
			return;

		const Functions& functions = _device.instance().functions();
		const VkDevice device = _device.logicalDevice().handle();

		// An image was taken, but maybe no list was sent since: nobody waits for its light, which must not be destroyed
		// before it turns on.
		if (_hasImage)
			_available[_next].value = _device.queue(rhi::QueueType::Graphics).flush();
		_hasImage = false;
		const VkResult result = functions.vkDeviceWaitIdle(device);
		if (result != VK_SUCCESS)
			LATTICE_LOG_ERROR(Renderer, "Could not wait for the GPU before the images of the window go (VkResult {})", static_cast<int>(result));

		for (const Image& image : _images) {
			_device.removeTexture(image.texture);
			functions.vkDestroySemaphore(device, image.finished, nullptr);
		}
		_images.clear();
		_swapChain.reset();
	}

	bool WindowSwapChain::acquire()
	{
		Queue& queue = _device.queue(rhi::QueueType::Graphics);
		Available& available = _available[_next];
		queue.wait(available.value);	// the GPU has finished with it: most often long ago

		const VkResult result = _device.instance().functions().vkAcquireNextImageKHR(_device.logicalDevice().handle(), _swapChain->handle(),
			UINT64_MAX, available.semaphore, VK_NULL_HANDLE, &_image);
		if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
			// Out of date: the window changed its size, which is normal.
			if (result != VK_ERROR_OUT_OF_DATE_KHR)
				LATTICE_LOG_ERROR(Renderer, "Could not get an image of the Vulkan swap chain (VkResult {})", static_cast<int>(result));
			return false;
		}

		_hasImage = true;
		queue.waitForImage(available.semaphore);
		if (!_images[_image].prepared)
			prepareImage();
		return true;
	}

	void WindowSwapChain::prepareImage()
	{
		// Once per image, so waiting for the last time costs nothing.
		Queue& queue = _device.queue(rhi::QueueType::Graphics);
		queue.wait(_preparationValue);

		_preparation->begin();
		_preparation->barrier(_swapChain->images()[_image], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
		_preparation->end();
		_preparationValue = queue.execute(_preparation->handle());
		_images[_image].prepared = _preparationValue != 0;
	}
}
