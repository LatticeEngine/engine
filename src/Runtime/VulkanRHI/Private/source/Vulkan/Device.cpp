#include "Vulkan/Device.h"

#include <algorithm>
#include <string>

#include "Logging/Logger.h"
#include "Platform/Window.h"
#include "Vulkan/CommandList.h"
#include "Vulkan/WindowSwapChain.h"

namespace lattice::vulkan {
	namespace {
		/// What a buffer can be used for. All can be copied from and to: that is how they are filled and read.
		VkBufferUsageFlags usageOf(rhi::BufferUsage usage)
		{
			constexpr VkBufferUsageFlags kCopies = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
			switch (usage) {
			case rhi::BufferUsage::Vertex: return kCopies | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
			case rhi::BufferUsage::Index: return kCopies | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
			// It can also hold the arguments of an indirect draw, or the instances.
			case rhi::BufferUsage::Storage:
				return kCopies | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
			}
			return kCopies;
		}
	}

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

		device->_memory = std::make_unique<MemoryAllocator>(*device->_instance, device->_card, *device->_device);

		device->_graphics = Queue::create(*device->_instance, *device->_device, device->_device->graphicsQueue());
		if (!device->_graphics)
			return nullptr;

		device->_compute = Queue::create(*device->_instance, *device->_device, device->_device->computeQueue());
		if (!device->_compute)
			return nullptr;

		device->_uploader = std::make_unique<Uploader>(*device->_instance, device->_card, *device->_device, *device->_memory);
		device->_constants = std::make_unique<ConstantAllocator>(*device->_instance, device->_card, *device->_device, *device->_memory);

		return device;
	}

	Device::~Device()
	{
		// The queues go with this object: the GPU must have finished. They are missing if create() stopped halfway.
		if (_device && _graphics && _compute)
			waitIdle();

		// Those nobody destroyed, before their memory goes.
		_buffers.forEach([this](const Buffer& buffer) { destroyBuffer(*_instance, *_device, *_memory, buffer); });
		_readbacks.forEach([this](const Readback& readback) { destroyBuffer(*_instance, *_device, *_memory, readback.buffer); });
		_pipelines.forEach([this](const Pipeline& pipeline) { destroyPipeline(*_instance, *_device, pipeline); });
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
		flushUploads();	// what waits is part of what must be finished
		const VkResult result = _instance->functions().vkDeviceWaitIdle(_device->handle());
		if (result != VK_SUCCESS) {
			// Most often VK_ERROR_DEVICE_LOST: the GPU was lost (driver crash or update).
			LATTICE_LOG_ERROR(Renderer, "Could not wait for the GPU (VkResult {})", static_cast<int>(result));
			return;
		}
		++_frame;	// everything is finished, this frame included
		releaseCompleted();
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
		releaseCompleted();
	}

	void Device::endFrame()
	{
		flushUploads();
		_ends[_slot] = { _frame, _graphics->lastList(), _compute->lastList() };
		_constants->retire(_frame);
		++_frame;
		_slot = (_slot + 1) % rhi::kFramesInFlight;
	}

	rhi::BufferHandle Device::createBuffer(const rhi::BufferDesc& desc)
	{
		if (!rhi::isValid(desc))
			return {};
		std::optional<Buffer> buffer = makeBuffer(*_instance, _card, *_device, *_memory, desc.size, usageOf(desc.usage), MemoryUse::Gpu);
		if (!buffer) {
			LATTICE_LOG_ERROR(Renderer, "Could not create buffer \"{}\" of {} bytes", desc.name, desc.size);
			return {};
		}

		setName(VK_OBJECT_TYPE_BUFFER, reinterpret_cast<std::uint64_t>(buffer->buffer), desc.name);

		// Last: once recorded, the copy needs the buffer to live until it is done.
		if (desc.initialData != nullptr && !_uploader->upload(buffer->buffer, desc.initialData, desc.size)) {
			LATTICE_LOG_ERROR(Renderer, "Could not create buffer \"{}\": its data could not be copied", desc.name);
			destroyBuffer(*_instance, *_device, *_memory, *buffer);
			return {};
		}

		buffer->stride = desc.stride;
		buffer->usage = desc.usage;
		const rhi::BufferHandle handle = _buffers.add(*buffer);
		if constexpr (rhi::kChecksStates) {
			if (desc.usage == rhi::BufferUsage::Storage)
				_bufferStates.add(handle, desc.name);
		}
		return handle;
	}

	bool Device::writeBuffer(rhi::BufferHandle handle, std::uint64_t offset, const void* data, std::uint64_t size)
	{
		const Buffer* const target = _buffers.get(handle);
		if (target == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Write into a null or destroyed buffer (slot {}, generation {})", handle.index, handle.generation);
			return false;
		}
		if (!rhi::canWrite(handle, target->usage, target->size, offset, size))
			return false;
		if (size == 0)
			return true;
		if (!_uploader->upload(target->buffer, data, size, offset)) {
			LATTICE_LOG_ERROR(Renderer, "Could not write {} bytes into a buffer (slot {})", size, handle.index);
			return false;
		}
		return true;
	}

	void Device::destroy(rhi::BufferHandle buffer)
	{
		// The GPU may still read it in this frame, or in one before.
		if (!buffer.isNull())
			_pendingBuffers.push_back({ buffer, _frame });
	}

	void Device::releaseCompleted()
	{
		_uploader->releaseCompleted(_graphics->completedList());
		const std::uint64_t completed = completedFrame();	// read once: the GPU keeps moving
		_constants->releaseCompleted(completed);
		std::erase_if(_pendingBuffers, [&](const Pending<rhi::BufferTag>& pending) {
			if (pending.frame > completed)
				return false;
			removeBuffer(pending.handle);
			return true;
		});
		std::erase_if(_pendingReadbacks, [&](const Pending<rhi::ReadbackTag>& pending) {
			if (pending.frame > completed)
				return false;
			removeReadback(pending.handle);
			return true;
		});
		std::erase_if(_pendingPipelines, [&](const Pending<rhi::PipelineTag>& pending) {
			if (pending.frame > completed)
				return false;
			removePipeline(pending.handle);
			return true;
		});
	}

	void Device::removeBuffer(rhi::BufferHandle handle)
	{
		if (const Buffer* const buffer = _buffers.get(handle))
			destroyBuffer(*_instance, *_device, *_memory, *buffer);
		_buffers.remove(handle);
		if constexpr (rhi::kChecksStates)
			_bufferStates.remove(handle);
	}

	std::optional<rhi::ReadbackData> Device::takeReadback(rhi::ReadbackHandle handle)
	{
		const Readback* const readback = _readbacks.get(handle);
		if (readback == nullptr || readback->destroyed) {
			LATTICE_LOG_ERROR(Renderer, "Take of a null, destroyed or already taken readback (slot {}, generation {})", handle.index, handle.generation);
			return std::nullopt;
		}
		// Not submitted yet, or the GPU has not reached it: not an error, the caller asks again.
		if (readback->frame == 0 || completedFrame() < readback->frame)
			return std::nullopt;

		// The bytes of a buffer: one row.
		rhi::ReadbackData data;
		data.width = readback->buffer.size;
		data.height = 1;
		const std::byte* const bytes = readback->buffer.allocation.mapped;
		data.pixels.assign(bytes, bytes + readback->buffer.size);

		// The GPU is done with it: no need to wait to release it.
		removeReadback(handle);
		return data;
	}

	void Device::destroy(rhi::ReadbackHandle handle)
	{
		Readback* const readback = _readbacks.get(handle);
		if (readback == nullptr || readback->destroyed)
			return;
		// The GPU may still have to write it.
		readback->destroyed = true;
		_pendingReadbacks.push_back({ handle, _frame });
	}

	void Device::removeReadback(rhi::ReadbackHandle handle)
	{
		if (const Readback* const readback = _readbacks.get(handle))
			destroyBuffer(*_instance, *_device, *_memory, readback->buffer);
		_readbacks.remove(handle);
	}

	rhi::PipelineHandle Device::createPipeline(const rhi::PipelineDesc& desc)
	{
		if (!rhi::isValid(desc))
			return {};
		const std::optional<Pipeline> pipeline = makePipeline(*_instance, *_device, desc);
		if (!pipeline)
			return {};
		setName(VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<std::uint64_t>(pipeline->pipeline), desc.name);
		return _pipelines.add(*pipeline);
	}

	void Device::destroy(rhi::PipelineHandle pipeline)
	{
		// The GPU may still draw with it in this frame, or in one before.
		if (!pipeline.isNull())
			_pendingPipelines.push_back({ pipeline, _frame });
	}

	void Device::removePipeline(rhi::PipelineHandle handle)
	{
		if (const Pipeline* const pipeline = _pipelines.get(handle))
			destroyPipeline(*_instance, *_device, *pipeline);
		_pipelines.remove(handle);
	}

	void Device::setName(VkObjectType type, std::uint64_t object, std::string_view name) const
	{
		const Functions& functions = _instance->functions();
		if (functions.vkSetDebugUtilsObjectNameEXT == nullptr || name.empty())
			return;
		const std::string text(name);	// Vulkan wants a 0 at the end
		VkDebugUtilsObjectNameInfoEXT info{ VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT };
		info.objectType = type;
		info.objectHandle = object;
		info.pObjectName = text.c_str();
		functions.vkSetDebugUtilsObjectNameEXT(_device->handle(), &info);	// a failure changes nothing for us
	}

	void Device::flushUploads()
	{
		const VkCommandBuffer copies = _uploader->close();
		if (copies == VK_NULL_HANDLE)
			return;
		const std::uint64_t list = _graphics->execute(copies);
		if (list != 0)
			_lastUpload = list;
		_uploader->retire(list);
	}

	Queue& Device::queue(rhi::QueueType type) const noexcept
	{
		return type == rhi::QueueType::Compute ? *_compute : *_graphics;
	}

	std::unique_ptr<rhi::CommandList> Device::createCommandList(rhi::QueueType queue)
	{
		const std::uint32_t family = queue == rhi::QueueType::Compute ? _card.families.compute : _card.families.graphics;
		return CommandList::create(*_instance, *_device, family, queue, this);
	}

	std::unique_ptr<rhi::SwapChain> Device::createSwapChain(platform::Window& window)
	{
		return WindowSwapChain::create(*this, static_cast<HWND>(window.nativeHandle().hwnd));
	}

	rhi::SyncPoint Device::submit(rhi::CommandList& list, std::initializer_list<rhi::SyncPoint> after)
	{
		flushUploads();	// first: list may use what they fill

		// This device created list: it is a vulkan::CommandList.
		const CommandList& commands = static_cast<CommandList&>(list);
		if constexpr (rhi::kChecksStates)
			_bufferStates.submit(commands.bufferStates());
		const rhi::QueueType type = commands.queue();
		Queue& target = queue(type);

		// The graphics queue made the copies.
		if (type == rhi::QueueType::Compute && _lastUpload != 0)
			target.waitForList(*_graphics, _lastUpload);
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
		const std::uint64_t value = target.execute(commands.handle());

		// Its copies are done with the frame it belongs to.
		for (const rhi::ReadbackHandle handle : commands.readbacks()) {
			if (Readback* const readback = _readbacks.get(handle))
				readback->frame = _frame;
		}
		return { type, value };
	}
}
