#include "Vulkan/Device.h"

#include <algorithm>

#include "Logging/Logger.h"
#include "Platform/Window.h"
#include "Vulkan/CommandList.h"
#include "Vulkan/WindowSwapChain.h"

namespace lattice::vulkan {
	std::unique_ptr<Device> Device::create()
	{
		std::unique_ptr<Device> device(new Device());

		device->_instance = Instance::create();
		if (!device->_instance)
			return nullptr;

		const std::optional<PhysicalDevice> card = pickPhysicalDevice(*device->_instance);
		if (!card)
			return nullptr;

		device->_card = *card;

		device->_device = LogicalDevice::create(*device->_instance, device->_card);
		if (!device->_device)
			return nullptr;

		device->_graphics = Queue::create(*device->_instance, *device->_device, device->_device->graphicsQueue());
		if (!device->_graphics)
			return nullptr;

		device->_compute = Queue::create(*device->_instance, *device->_device, device->_device->computeQueue());
		if (!device->_compute)
			return nullptr;

		return device;
	}

	Device::~Device()
	{
		// The queues go with this object: the GPU must have finished. They are missing if create() stopped halfway.
		if (_device && _graphics && _compute)
			waitIdle();
	}

	rhi::Backend Device::backend() const noexcept
	{
		return rhi::Backend::Vulkan;
	}

	std::string_view Device::adapterName() const noexcept
	{
		return _card.name;
	}

	void Device::waitIdle()
	{
		const VkResult result = _instance->functions().vkDeviceWaitIdle(_device->handle());
		if (result != VK_SUCCESS) {
			// Most often VK_ERROR_DEVICE_LOST: the GPU was lost (driver crash or update).
			LATTICE_LOG_ERROR(Renderer, "Could not wait for the GPU (VkResult {})", static_cast<int>(result));
			return;
		}
		++_frame;	// everything is finished, this frame included
	}

	std::uint64_t Device::currentFrame() const
	{
		return _frame;
	}

	std::uint64_t Device::completedFrame() const
	{
		const std::uint64_t graphics = _graphics->completedList();
		const std::uint64_t compute = _compute->completedList();

		// All of them, unless the GPU has not reached the end of one. Only the last frames can be in this case.
		std::uint64_t completed = _frame - 1;
		for (const FrameEnd& end : _ends) {
			const bool finished = graphics >= end.graphics && compute >= end.compute;
			if (!finished)
				completed = std::min(completed, end.number - 1);
		}
		return completed;
	}

	void Device::beginFrame()
	{
		// The frame that used this place, kFramesInFlight frames ago. The first time, its numbers are 0: nothing to wait for.
		const FrameEnd& end = _ends[_slot];
		_graphics->wait(end.graphics);
		_compute->wait(end.compute);
	}

	void Device::endFrame()
	{
		_ends[_slot] = { _frame, _graphics->lastList(), _compute->lastList() };
		++_frame;
		_slot = (_slot + 1) % rhi::kFramesInFlight;
	}

	Queue& Device::queue(rhi::QueueType type) const noexcept
	{
		return type == rhi::QueueType::Compute ? *_compute : *_graphics;
	}

	std::unique_ptr<rhi::CommandList> Device::createCommandList(rhi::QueueType queue)
	{
		const std::uint32_t family = queue == rhi::QueueType::Compute ? _card.families.compute : _card.families.graphics;
		return CommandList::create(*_instance, *_device, family, queue, &_textures);
	}

	std::unique_ptr<rhi::SwapChain> Device::createSwapChain(platform::Window& window)
	{
		return WindowSwapChain::create(*this, static_cast<HWND>(window.nativeHandle().hwnd));
	}

	rhi::SyncPoint Device::submit(rhi::CommandList& list, std::initializer_list<rhi::SyncPoint> after)
	{
		// This device created list: it is a vulkan::CommandList.
		const CommandList& commands = static_cast<CommandList&>(list);
		const rhi::QueueType type = commands.queue();
		Queue& target = queue(type);

		for (const rhi::SyncPoint& point : after) {
			const Queue& other = queue(point.queue);
			if (point.value > other.lastList()) {
				// Waiting for it would stop the queue for ever.
				LATTICE_LOG_ERROR(Renderer, "A command list cannot wait for list {} of the {} queue: only {} were submitted", point.value,
					point.queue == rhi::QueueType::Compute ? "compute" : "graphics", other.lastList());
				continue;
			}
			// The lists of the same queue already run in order.
			if (point.queue != type)
				target.waitForList(other, point.value);
		}
		return { type, target.execute(commands.handle()) };
	}
}
