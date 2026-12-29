#include "Vulkan/CommandList.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>

#include "Logging/Logger.h"
#include "Vulkan/Device.h"
#include "Vulkan/ImageBarrier.h"

namespace lattice::vulkan {
	namespace {
		/// What the GPU does with a buffer in some state: which parts of it (stages), and how (accesses).
		struct BufferUse {
			VkPipelineStageFlags2 stages;
			VkAccessFlags2 accesses;
		};

		/// Nothing for the states that only a texture can have.
		std::optional<BufferUse> bufferUseOf(rhi::ResourceState state)
		{
			switch (state) {
			case rhi::ResourceState::CopySource:
				return BufferUse{ VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT };
			case rhi::ResourceState::CopyDest:
				return BufferUse{ VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT };
			case rhi::ResourceState::ShaderRead:	// an instance buffer too
				return BufferUse{ VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT
					| VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
					VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT };
			case rhi::ResourceState::ComputeRead:
				return BufferUse{ VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT };
			case rhi::ResourceState::ShaderWrite:
				return BufferUse{ VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT };
			case rhi::ResourceState::IndirectArgument:
				return BufferUse{ VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT };
			default:
				return std::nullopt;
			}
		}

		/// The numbers of the bits that are set in a mask, from the lowest: for (const std::uint32_t slot : slotsOf(mask)).
		class SlotRange {
		public:
			struct Iterator {
				std::uint32_t left;
				std::uint32_t operator*() const { return static_cast<std::uint32_t>(std::countr_zero(left)); }
				Iterator& operator++() { left &= left - 1; return *this; }	// clears the lowest bit
				bool operator!=(const Iterator& other) const { return left != other.left; }
			};
			explicit SlotRange(std::uint32_t mask) : _mask(mask) {}
			[[nodiscard]] Iterator begin() const { return { _mask }; }
			[[nodiscard]] Iterator end() const { return { 0 }; }
		private:
			std::uint32_t _mask;
		};
		SlotRange slotsOf(std::uint32_t mask) { return SlotRange(mask); }

		// The GPU reads the numbers of the RHI as they are.
		static_assert(sizeof(rhi::DrawIndexedArguments) == sizeof(VkDrawIndexedIndirectCommand)
			&& offsetof(rhi::DrawIndexedArguments, indexCount) == offsetof(VkDrawIndexedIndirectCommand, indexCount)
			&& offsetof(rhi::DrawIndexedArguments, instanceCount) == offsetof(VkDrawIndexedIndirectCommand, instanceCount)
			&& offsetof(rhi::DrawIndexedArguments, firstIndex) == offsetof(VkDrawIndexedIndirectCommand, firstIndex)
			&& offsetof(rhi::DrawIndexedArguments, baseVertex) == offsetof(VkDrawIndexedIndirectCommand, vertexOffset)
			&& offsetof(rhi::DrawIndexedArguments, firstInstance) == offsetof(VkDrawIndexedIndirectCommand, firstInstance));
		static_assert(sizeof(rhi::DispatchArguments) == sizeof(VkDispatchIndirectCommand));

		/// Whether a texture can be in this state: it must have been created for that.
		bool canBeIn(const Texture& texture, rhi::ResourceState state)
		{
			switch (state) {
			case rhi::ResourceState::Present: return !texture.ownedByDevice;
			case rhi::ResourceState::RenderTarget: return texture.usage == rhi::TextureUsage::RenderTarget;
			case rhi::ResourceState::DepthWrite: return texture.usage == rhi::TextureUsage::DepthTarget;
			case rhi::ResourceState::ShaderWrite: return texture.usage == rhi::TextureUsage::Storage;
			case rhi::ResourceState::CopySource: return texture.canBeCopied;
			case rhi::ResourceState::ShaderRead:
			case rhi::ResourceState::ComputeRead: return texture.ownedByDevice;	// not the images of a window
			default: return false;
			}
		}

		/// Makes one use of a whole buffer wait for another.
		void bufferBarrier(const Functions& functions, VkCommandBuffer commands, VkBuffer buffer, const BufferUse& before, const BufferUse& after)
		{
			VkBufferMemoryBarrier2 change{ VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2 };
			change.srcStageMask = before.stages;	// who must have finished...
			change.srcAccessMask = before.accesses;
			change.dstStageMask = after.stages;		// ...and who must wait
			change.dstAccessMask = after.accesses;
			change.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;	// both queues have it at once
			change.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			change.buffer = buffer;
			change.size = VK_WHOLE_SIZE;

			VkDependencyInfo info{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
			info.bufferMemoryBarrierCount = 1;
			info.pBufferMemoryBarriers = &change;
			functions.vkCmdPipelineBarrier2(commands, &info);
		}
	}

	std::unique_ptr<CommandList> CommandList::create(const Instance& instance, const LogicalDevice& device, std::uint32_t family,
		rhi::QueueType queue, Device* owner)
	{
		std::unique_ptr<CommandList> list(new CommandList());
		list->_functions = instance.functions();
		list->_device = device.handle();
		list->_queue = queue;
		list->_owner = owner;

		VkCommandPoolCreateInfo poolInfo{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
		poolInfo.queueFamilyIndex = family;
		for (Recording& recording : list->_recordings) {
			const VkResult created = list->_functions.vkCreateCommandPool(list->_device, &poolInfo, nullptr, &recording.pool);
			if (created != VK_SUCCESS) {
				LATTICE_LOG_ERROR(Renderer, "Could not create a Vulkan command pool (VkResult {})", static_cast<int>(created));
				return nullptr;
			}

			VkCommandBufferAllocateInfo info{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
			info.commandPool = recording.pool;
			info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;	// sent to a queue, not called by another list
			info.commandBufferCount = 1;
			const VkResult allocated = list->_functions.vkAllocateCommandBuffers(list->_device, &info, &recording.commands);
			if (allocated != VK_SUCCESS) {
				LATTICE_LOG_ERROR(Renderer, "Could not create a Vulkan command buffer (VkResult {})", static_cast<int>(allocated));
				return nullptr;	// the destructor of list destroys the pools
			}
			recording.descriptors = std::make_unique<DescriptorPools>(instance, device);
		}

		return list;
	}

	CommandList::~CommandList()
	{
		for (Recording& recording : _recordings) {
			destroyStaging(recording);
			if (recording.pool != VK_NULL_HANDLE) {
				_functions.vkDestroyCommandPool(_device, recording.pool, nullptr);
			}
		}
	}

	void CommandList::begin()
	{
		// The oldest recording. Forgets its commands, and keeps their memory for the next ones.
		_slot = (_slot + 1) % rhi::kFramesInFlight;
		const VkResult reset = _functions.vkResetCommandPool(_device, _recordings[_slot].pool, 0);
		if (reset != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not reset a Vulkan command pool (VkResult {})", static_cast<int>(reset));
			return;
		}

		destroyStaging(_recordings[_slot]);
		_recordings[_slot].descriptors->reset();
		_readbacks.clear();
		_target = {};
		_targetFormat = rhi::Format::Unknown;
		_depthFormat = rhi::Format::Unknown;
		_pipeline.reset();
		_vertices = {};
		_indices = {};
		_instances = {};
		_instanceStorage = {};
		_computePipeline.reset();
		_resources = {};
		_draws = {};
		_dispatches = {};
		_dispatches.point = VK_PIPELINE_BIND_POINT_COMPUTE;
		_rendering = {};
		if constexpr (rhi::kChecksStates) {
			if (_owner != nullptr)
				_bufferStates.begin(_owner->bufferStates());
		}

		VkCommandBufferBeginInfo info{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
		info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;	// sent once, then written again
		const VkResult begun = _functions.vkBeginCommandBuffer(handle(), &info);
		if (begun != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not open a Vulkan command buffer (VkResult {})", static_cast<int>(begun));
			return;
		}

		// Until setScissor(), nothing is drawn, as in D3D12: Vulkan would draw anywhere.
		if (_owner != nullptr && _queue == rhi::QueueType::Graphics) {
			const VkRect2D nothing{};
			const VkViewport anything{ 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f };
			_functions.vkCmdSetScissor(handle(), 0, 1, &nothing);
			_functions.vkCmdSetViewport(handle(), 0, 1, &anything);
		}
	}

	void CommandList::end()
	{
		endRendering();
		// The commands give no result: what went wrong since begin() is said here.
		const VkResult result = _functions.vkEndCommandBuffer(handle());
		if (result != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not close a Vulkan command buffer (VkResult {})", static_cast<int>(result));
		}
	}

	void CommandList::barrier(rhi::TextureHandle texture, rhi::ResourceState before, rhi::ResourceState after)
	{
		const Texture* const resource = _owner != nullptr ? _owner->texture(texture) : nullptr;
		if (resource == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Barrier on a null or destroyed texture (slot {}, generation {})", texture.index, texture.generation);
			return;
		}
		if (!rhi::canUseStates(_queue, before, after))
			return;
		for (const rhi::ResourceState state : { before, after }) {
			if (!canBeIn(*resource, state)) {
				LATTICE_LOG_ERROR(Renderer, "Barrier ignored: this texture cannot be in the {} state (slot {})", rhi::toString(state), texture.index);
				return;
			}
		}
		// Nothing to wait for between two reads, and draws already run in order.
		if (before == after && before != rhi::ResourceState::ShaderWrite)
			return;
		const std::optional<ImageUse> from = imageUseOf(before);
		const std::optional<ImageUse> to = imageUseOf(after);
		if (!from || !to)
			return;	// canBeIn() refused them
		endRendering();
		imageBarrier(_functions, handle(), resource->image, aspectOf(resource->format), *from, *to);
	}

	void CommandList::clearRenderTarget(rhi::TextureHandle target, const math::Vec4& color)
	{
		if (!isGraphics("clearRenderTarget"))
			return;
		const Texture* const resource = _owner != nullptr ? _owner->texture(target) : nullptr;
		if (resource == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Clear of a null or destroyed texture (slot {}, generation {})", target.index, target.generation);
			return;
		}
		if (resource->usage != rhi::TextureUsage::RenderTarget) {
			LATTICE_LOG_ERROR(Renderer, "Clear of a texture that is not a render target (slot {})", target.index);
			return;
		}
		clear(resource->view, resource->size, color);
	}

	void CommandList::barrier(rhi::BufferHandle handle, rhi::ResourceState before, rhi::ResourceState after)
	{
		const Buffer* const buffer = _owner != nullptr ? _owner->buffer(handle) : nullptr;
		if (buffer == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Barrier on a null or destroyed buffer (slot {}, generation {})", handle.index, handle.generation);
			return;
		}
		if (buffer->usage != rhi::BufferUsage::Storage) {
			LATTICE_LOG_ERROR(Renderer, "Barrier on a buffer that is not a storage buffer (slot {})", handle.index);
			return;
		}
		if (!rhi::canUseStates(_queue, before, after))
			return;
		const std::optional<BufferUse> from = bufferUseOf(before);
		const std::optional<BufferUse> to = bufferUseOf(after);
		if (!from || !to) {
			LATTICE_LOG_ERROR(Renderer, "Barrier ignored: a buffer cannot be in the {} state (slot {})", rhi::toString(from ? after : before), handle.index);
			return;
		}
		if constexpr (rhi::kChecksStates)
			_bufferStates.barrier(handle, before, after);

		// Nothing to wait for between two reads. Two writes must stay in order, those of copies too, unlike in D3D12.
		if (before == after && before != rhi::ResourceState::ShaderWrite && before != rhi::ResourceState::CopyDest)
			return;
		endRendering();
		bufferBarrier(_functions, this->handle(), buffer->buffer, *from, *to);
	}

	void CommandList::updateBuffer(rhi::BufferHandle handle, std::uint32_t offset, const void* data, std::uint32_t size)
	{
		const Buffer* const buffer = storageBuffer(handle, offset, size, "Update");
		if (buffer == nullptr)
			return;
		if (data == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Update of a buffer from a null pointer (slot {})", handle.index);
			return;
		}

		const std::optional<Buffer> staging = makeBuffer(_owner->instance(), _owner->card(), _owner->logicalDevice(), _owner->memory(), size,
			VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload);
		if (!staging) {
			LATTICE_LOG_ERROR(Renderer, "Could not update {} bytes of a buffer (slot {})", size, handle.index);
			return;
		}
		std::memcpy(staging->allocation.mapped, data, size);
		_recordings[_slot].staging.push_back(*staging);

		checkState(handle, { rhi::ResourceState::CopyDest });
		endRendering();
		const VkBufferCopy region{ 0, offset, size };
		_functions.vkCmdCopyBuffer(this->handle(), staging->buffer, buffer->buffer, 1, &region);
	}

	rhi::ReadbackHandle CommandList::readBuffer(rhi::BufferHandle handle, std::uint32_t offset, std::uint32_t size)
	{
		const Buffer* const buffer = storageBuffer(handle, offset, size, "Read");
		if (buffer == nullptr)
			return {};

		const std::optional<Buffer> copy = makeBuffer(_owner->instance(), _owner->card(), _owner->logicalDevice(), _owner->memory(), size,
			VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Readback);
		if (!copy) {
			LATTICE_LOG_ERROR(Renderer, "Could not read {} bytes of a buffer (slot {})", size, handle.index);
			return {};
		}

		checkState(handle, { rhi::ResourceState::CopySource });
		endRendering();
		const VkBufferCopy region{ offset, 0, size };
		_functions.vkCmdCopyBuffer(this->handle(), buffer->buffer, copy->buffer, 1, &region);
		// The program is a reader as the others: the bytes must have left the caches of the GPU.
		bufferBarrier(_functions, this->handle(), copy->buffer, { VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT },
			{ VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT });

		const rhi::ReadbackHandle added = _owner->addReadback({ *copy });
		_readbacks.push_back(added);
		return added;
	}

	rhi::ReadbackHandle CommandList::readTexture(rhi::TextureHandle handle, std::uint32_t level)
	{
		const Texture* const texture = _owner != nullptr ? _owner->texture(handle) : nullptr;
		if (texture == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Read of a null or destroyed texture (slot {}, generation {})", handle.index, handle.generation);
			return {};
		}
		if (!rhi::canRead(handle, texture->format, level, texture->levelCount))
			return {};
		if (!texture->canBeCopied) {
			LATTICE_LOG_ERROR(Renderer, "Read of an image of a window whose driver does not let copy it (slot {})", handle.index);
			return {};
		}
		// As on D3D12, whose compute queue cannot change the state of these.
		const bool isSampled = texture->usage == rhi::TextureUsage::Sampled;
		if (isSampled && _queue == rhi::QueueType::Compute) {
			LATTICE_LOG_ERROR(Renderer, "Read of a sampled texture in a command list of the compute queue, which cannot change its state (slot {})", handle.index);
			return {};
		}

		// The rows follow each other in the copy, with nothing between them.
		const LevelLayout layout = levelLayoutsOf(texture->format, texture->size, level + 1).back();
		const std::uint64_t size = std::uint64_t{ layout.rowSize } * layout.rowCount;
		const std::optional<Buffer> copy = makeBuffer(_owner->instance(), _owner->card(), _owner->logicalDevice(), _owner->memory(), size,
			VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Readback);
		if (!copy) {
			LATTICE_LOG_ERROR(Renderer, "Could not read a texture of {}x{} (slot {})", layout.width, layout.height, handle.index);
			return {};
		}

		// A sampled texture is always ready for the shaders: it leaves this state for the time of the copy. The caller puts the
		// others in CopySource.
		endRendering();
		constexpr VkImageAspectFlags kColors = VK_IMAGE_ASPECT_COLOR_BIT;
		const ImageUse read = *imageUseOf(rhi::ResourceState::ShaderRead);
		const ImageUse copied = *imageUseOf(rhi::ResourceState::CopySource);
		if (isSampled)
			imageBarrier(_functions, this->handle(), texture->image, kColors, read, copied);
		VkBufferImageCopy region{};
		region.imageSubresource = { kColors, level, 0, 1 };	// of a cube, the first face
		region.imageExtent = { layout.width, layout.height, 1 };
		_functions.vkCmdCopyImageToBuffer(this->handle(), texture->image, copied.layout, copy->buffer, 1, &region);
		if (isSampled)
			imageBarrier(_functions, this->handle(), texture->image, kColors, copied, read);
		// As in readBuffer.
		bufferBarrier(_functions, this->handle(), copy->buffer, { VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT },
			{ VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT });

		const rhi::ReadbackHandle added = _owner->addReadback({ *copy, texture->format, layout.width, layout.height });
		_readbacks.push_back(added);
		return added;
	}

	const Buffer* CommandList::storageBuffer(rhi::BufferHandle handle, std::uint32_t offset, std::uint64_t size, std::string_view verb) const
	{
		const Buffer* const buffer = _owner != nullptr ? _owner->buffer(handle) : nullptr;
		if (buffer == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "{} of a null or destroyed buffer (slot {}, generation {})", verb, handle.index, handle.generation);
			return nullptr;
		}
		return rhi::canCopyPart(handle, buffer->usage, buffer->size, offset, size, verb) ? buffer : nullptr;
	}

	const Buffer* CommandList::argumentBuffer(rhi::BufferHandle handle, std::uint32_t offset, std::uint64_t size, std::string_view verb) const
	{
		if (offset % 4 != 0) {
			LATTICE_LOG_ERROR(Renderer, "{} from byte {} of a buffer: it must be a multiple of 4 (slot {})", verb, offset, handle.index);
			return nullptr;
		}
		return storageBuffer(handle, offset, size, verb);
	}

	void CommandList::checkState(rhi::BufferHandle handle, rhi::StateSet accepted)
	{
		if constexpr (rhi::kChecksStates)
			_bufferStates.use(handle, accepted);
	}

	void CommandList::destroyStaging(Recording& recording)
	{
		// Only a list with an owner has some.
		for (const Buffer& staging : recording.staging)
			destroyBuffer(_owner->instance(), _owner->logicalDevice(), _owner->memory(), staging);
		recording.staging.clear();
	}

	bool CommandList::isGraphics(std::string_view call) const
	{
		if (_queue == rhi::QueueType::Graphics)
			return true;
		LATTICE_LOG_ERROR(Renderer, "{} ignored: a command list of the compute queue cannot draw", call);
		return false;
	}

	void CommandList::setRenderTarget(rhi::TextureHandle target, rhi::TextureHandle depth)
	{
		if (!isGraphics("setRenderTarget"))
			return;
		// Without a target but with a depth, the draws only write the depth.
		const Texture* const resource = _owner != nullptr ? _owner->texture(target) : nullptr;
		const bool isDepthOnly = target.isNull() && !depth.isNull();
		if (resource == nullptr && !isDepthOnly) {
			LATTICE_LOG_ERROR(Renderer, "Render target is a null or destroyed texture (slot {}, generation {})", target.index, target.generation);
			return;
		}
		if (resource != nullptr && resource->usage != rhi::TextureUsage::RenderTarget) {
			LATTICE_LOG_ERROR(Renderer, "Render target is a texture that is not a render target (slot {})", target.index);
			return;
		}
		// A null handle means no depth target; any other must be one.
		const Texture* const depthResource = _owner != nullptr ? _owner->texture(depth) : nullptr;
		if (!depth.isNull() && (depthResource == nullptr || depthResource->usage != rhi::TextureUsage::DepthTarget)) {
			LATTICE_LOG_ERROR(Renderer, "Depth target is a destroyed texture or not a depth target (slot {}, generation {})", depth.index, depth.generation);
			return;
		}

		// Only noted: the rendering begins with the first draw.
		Targets targets;
		if (resource != nullptr) {
			targets.color = resource->view;
			targets.size = resource->size;
		}
		if (depthResource != nullptr) {
			// Vulkan wants the area drawn to be inside both images.
			const VkExtent2D size = depthResource->size;
			targets.depth = depthResource->view;
			targets.size = resource == nullptr ? size : VkExtent2D{ std::min(targets.size.width, size.width), std::min(targets.size.height, size.height) };
		}
		_target = targets;
		_targetFormat = resource != nullptr ? resource->format : rhi::Format::Unknown;
		_depthFormat = depthResource != nullptr ? depthResource->format : rhi::Format::Unknown;
	}

	void CommandList::setViewport(const rhi::Viewport& viewport)
	{
		if (!isGraphics("setViewport"))
			return;
		// From the bottom, with a negative height: up is then up, as in D3D12.
		const VkViewport flipped{ viewport.x, viewport.y + viewport.height, viewport.width, -viewport.height, viewport.minDepth, viewport.maxDepth };
		_functions.vkCmdSetViewport(handle(), 0, 1, &flipped);
	}

	void CommandList::setScissor(const rhi::Rect& rect)
	{
		if (!isGraphics("setScissor"))
			return;
		// Vulkan refuses a rectangle that starts before 0 or ends too far: only the part it accepts. In 64 bits, or the sum
		// could go past the largest number.
		constexpr std::int64_t kLast = INT32_MAX;
		const std::int64_t left = std::clamp<std::int64_t>(rect.x, 0, kLast);
		const std::int64_t top = std::clamp<std::int64_t>(rect.y, 0, kLast);
		const std::int64_t right = std::clamp<std::int64_t>(static_cast<std::int64_t>(rect.x) + rect.width, left, kLast);
		const std::int64_t bottom = std::clamp<std::int64_t>(static_cast<std::int64_t>(rect.y) + rect.height, top, kLast);
		const VkRect2D scissor{ { static_cast<std::int32_t>(left), static_cast<std::int32_t>(top) },
			{ static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top) } };
		_functions.vkCmdSetScissor(handle(), 0, 1, &scissor);
	}

	void CommandList::setPipeline(rhi::PipelineHandle handle)
	{
		if (!isGraphics("setPipeline"))
			return;
		const Pipeline* const pipeline = _owner != nullptr ? _owner->pipeline(handle) : nullptr;
		if (pipeline == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Set of a null or destroyed pipeline (slot {}, generation {})", handle.index, handle.generation);
			return;
		}
		_pipeline = *pipeline;
		_functions.vkCmdBindPipeline(this->handle(), VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->pipeline);
	}

	bool CommandList::canDraw() const
	{
		if (!_pipeline) {
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: no pipeline is set");
			return false;
		}
		if (_pipeline->renderTargetFormat != _targetFormat) {
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: {}", _targetFormat == rhi::Format::Unknown
				? "no render target is set"
				: "the pipeline has another renderTargetFormat than the render target");
			return false;
		}
		if (_pipeline->depthFormat != _depthFormat) {
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: {}", _depthFormat == rhi::Format::Unknown
				? "the pipeline has a depthFormat, and no depth target is set"
				: "a depth target is set, and the pipeline has another depthFormat");
			return false;
		}
		if (!canUse(_pipeline->uses, "Draw"))
			return false;
		if (_pipeline->readsVertices && _vertices.stride != _pipeline->vertexStride) {
			if (_vertices.stride == 0)
				LATTICE_LOG_ERROR(Renderer, "Draw skipped: the pipeline reads a vertex buffer, and none with a stride is set");
			else
				LATTICE_LOG_ERROR(Renderer, "Draw skipped: a vertex is {} bytes for the pipeline, and {} in the vertex buffer", _pipeline->vertexStride, _vertices.stride);
			return false;
		}
		return true;
	}

	void CommandList::setConstants(std::uint32_t slot, const void* data, std::uint32_t size)
	{
		if (slot >= rhi::kMaxConstantBufferSlots) {
			LATTICE_LOG_ERROR(Renderer, "Set of constants at slot b{}: the last slot is b{}", slot, rhi::kMaxConstantBufferSlots - 1);
			return;
		}
		if (data == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Set of constants at slot b{} from a null pointer", slot);
			return;
		}
		if (_owner == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Set of constants at slot b{} in a list that has no device", slot);
			return;
		}
		const std::optional<ConstantAllocator::Allocation> allocation = _owner->constants().allocate(size);
		if (!allocation)
			return;		// the allocator logged why
		std::memcpy(allocation->bytes, data, size);
		_resources.constants[slot] = { allocation->page, allocation->offset, size };
	}

	void CommandList::setTexture(std::uint32_t slot, rhi::TextureHandle handle)
	{
		if (slot >= rhi::kMaxTextureSlots) {
			LATTICE_LOG_ERROR(Renderer, "Set of a texture at slot t{}: the last slot is t{}", slot, rhi::kMaxTextureSlots - 1);
			return;
		}
		const Texture* const texture = _owner != nullptr ? _owner->texture(handle) : nullptr;
		if (texture == nullptr || !texture->ownedByDevice) {
			LATTICE_LOG_ERROR(Renderer, "Set at slot t{} of a texture that is {}", slot, texture == nullptr ? "null or destroyed" : "a back buffer, which shaders cannot read");
			return;
		}
		_resources.textures[slot] = handle;	// the next draw gives it to the shaders
		_resources.buffers[slot] = {};		// they share the slot
	}

	void CommandList::setSampler(std::uint32_t slot, rhi::SamplerHandle handle)
	{
		if (slot >= rhi::kMaxSamplerSlots) {
			LATTICE_LOG_ERROR(Renderer, "Set of a sampler at slot s{}: the last slot is s{}", slot, rhi::kMaxSamplerSlots - 1);
			return;
		}
		if (_owner == nullptr || _owner->sampler(handle) == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Set of a null sampler at slot s{}", slot);
			return;
		}
		_resources.samplers[slot] = handle;
	}

	void CommandList::setBuffer(std::uint32_t slot, rhi::BufferHandle handle)
	{
		if (slot >= rhi::kMaxTextureSlots) {
			LATTICE_LOG_ERROR(Renderer, "Set of a buffer at slot t{}: the last slot is t{}", slot, rhi::kMaxTextureSlots - 1);
			return;
		}
		const Buffer* const buffer = _owner != nullptr ? _owner->buffer(handle) : nullptr;
		if (buffer == nullptr || buffer->usage != rhi::BufferUsage::Storage) {
			LATTICE_LOG_ERROR(Renderer, "Set at slot t{} of a buffer that is {}", slot, buffer == nullptr ? "null or destroyed" : "not a storage buffer");
			return;
		}
		_resources.buffers[slot] = handle;
		_resources.textures[slot] = {};	// they share the slot
	}

	void CommandList::setStorageBuffer(std::uint32_t slot, rhi::BufferHandle handle)
	{
		if (slot >= rhi::kMaxStorageSlots) {
			LATTICE_LOG_ERROR(Renderer, "Set of a buffer at slot u{}: the last slot is u{}", slot, rhi::kMaxStorageSlots - 1);
			return;
		}
		const Buffer* const buffer = _owner != nullptr ? _owner->buffer(handle) : nullptr;
		if (buffer == nullptr || buffer->usage != rhi::BufferUsage::Storage) {
			LATTICE_LOG_ERROR(Renderer, "Set at slot u{} of a buffer that is {}", slot, buffer == nullptr ? "null or destroyed" : "not a storage buffer");
			return;
		}
		_resources.storageBuffers[slot] = handle;
		_resources.storageTextures[slot] = {};
	}

	void CommandList::setStorageTexture(std::uint32_t slot, rhi::TextureHandle handle, std::uint32_t level)
	{
		if (slot >= rhi::kMaxStorageSlots) {
			LATTICE_LOG_ERROR(Renderer, "Set of a texture at slot u{}: the last slot is u{}", slot, rhi::kMaxStorageSlots - 1);
			return;
		}
		const Texture* const texture = _owner != nullptr ? _owner->texture(handle) : nullptr;
		if (texture == nullptr || texture->levelViews.empty()) {
			LATTICE_LOG_ERROR(Renderer, "Set at slot u{} of a texture that is {}", slot, texture == nullptr ? "null or destroyed" : "not a storage texture");
			return;
		}
		if (level >= texture->levelViews.size()) {
			LATTICE_LOG_ERROR(Renderer, "Set at slot u{} of level {} of a texture that has {}", slot, level, texture->levelViews.size());
			return;
		}
		_resources.storageTextures[slot] = { handle, level };
		_resources.storageBuffers[slot] = {};
	}

	bool CommandList::canUse(const rhi::ShaderUses& uses, std::string_view what) const
	{
		for (const std::uint32_t slot : slotsOf(uses.constantsRead)) {
			const std::uint32_t needed = uses.constantSizes[slot];
			const Constants& constants = _resources.constants[slot];
			if (constants.page == VK_NULL_HANDLE) {
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline reads b{}, and no setConstants set it", what, slot);
				return false;
			}
			if (constants.size < needed) {
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline reads {} bytes at b{}, setConstants set only {}", what, needed, slot, constants.size);
				return false;
			}
		}
		for (const std::uint32_t slot : slotsOf(uses.texturesRead)) {
			const rhi::TextureHandle handle = _resources.textures[slot];
			const Texture* const texture = _owner != nullptr ? _owner->texture(handle) : nullptr;
			if (texture == nullptr) {
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline reads t{}, and {}", what, slot, handle.isNull() ? "no setTexture set it" : "its texture is destroyed");
				return false;
			}
			// The GPU would read the view of one as the other.
			const bool readsCube = (uses.cubesRead >> slot & 1) != 0;
			if (texture->isCube != readsCube) {
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline reads {} at t{}, and its texture is {}", what, readsCube ? "a cube" : "a flat texture", slot, readsCube ? "flat" : "a cube");
				return false;
			}
		}

		// A buffer at the register of a letter, with the bytes of an element in the shader.
		const auto hasBuffer = [&](char letter, std::uint32_t slot, rhi::BufferHandle handle, std::uint32_t stride, std::string_view setter) {
			const Buffer* const buffer = _owner != nullptr ? _owner->buffer(handle) : nullptr;
			if (buffer == nullptr) {
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline uses {}{}, and {}{}", what, letter, slot,
					handle.isNull() ? "its buffer was not set with " : "its buffer is destroyed", handle.isNull() ? setter : "");
				return false;
			}
			// The shader would read the wrong bytes.
			if (buffer->stride != stride) {
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the elements of {}{} are {} bytes in the shader, and {} in the buffer", what, letter, slot, stride, buffer->stride);
				return false;
			}
			return true;
		};
		for (const std::uint32_t slot : slotsOf(uses.buffersRead)) {
			if (!hasBuffer('t', slot, _resources.buffers[slot], uses.bufferStrides[slot], "setBuffer"))
				return false;
		}
		for (const std::uint32_t slot : slotsOf(uses.storageBuffersUsed)) {
			if (!hasBuffer('u', slot, _resources.storageBuffers[slot], uses.storageStrides[slot], "setStorageBuffer"))
				return false;
		}

		for (const std::uint32_t slot : slotsOf(uses.storageTexturesUsed)) {
			const rhi::TextureHandle handle = _resources.storageTextures[slot].texture;
			const Texture* const texture = _owner != nullptr ? _owner->texture(handle) : nullptr;
			if (texture == nullptr) {
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline uses u{}, and {}", what, slot, handle.isNull() ? "its texture was not set with setStorageTexture" : "its texture is destroyed");
				return false;
			}
			const bool writesCube = (uses.cubesWritten >> slot & 1) != 0;
			if (texture->isCube != writesCube) {
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline writes {} at u{}, and its texture is {}", what, writesCube ? "a cube" : "a flat texture", slot, writesCube ? "flat" : "a cube");
				return false;
			}
		}
		for (const std::uint32_t slot : slotsOf(uses.samplersRead)) {
			if (_resources.samplers[slot].isNull()) {
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline reads s{}, and no setSampler set it", what, slot);
				return false;
			}
		}
		return true;
	}

	void CommandList::checkStates(const rhi::ShaderUses& uses, bool isCompute)
	{
		if constexpr (rhi::kChecksStates) {
			using enum rhi::ResourceState;
			const rhi::StateSet read = isCompute ? rhi::StateSet{ ShaderRead, ComputeRead } : rhi::StateSet{ ShaderRead };
			for (const std::uint32_t slot : slotsOf(uses.buffersRead))
				checkState(_resources.buffers[slot], read);
			for (const std::uint32_t slot : slotsOf(uses.storageBuffersUsed))
				checkState(_resources.storageBuffers[slot], { ShaderWrite });
		}
	}

	bool CommandList::bindResources(Binding& binding, const rhi::ShaderUses& uses, const PipelineLayout& layout)
	{
		if (layout.bindingCount == 0)
			return true;

		// A set names a texture, a buffer, or a page for each slot. It does not say where the constants are in the page: the
		// offsets are given when the set is bound, so that most draws need no new set. This is what "dynamic" means in the type
		// of the descriptor.
		const Resources& bound = binding.resources;
		bool isNewSet = binding.layout != layout.set;
		bool isMoved = false;
		for (const std::uint32_t slot : slotsOf(uses.constantsRead)) {
			isNewSet |= bound.constants[slot].page != _resources.constants[slot].page;
			isMoved |= bound.constants[slot].offset != _resources.constants[slot].offset;
		}
		for (const std::uint32_t slot : slotsOf(uses.texturesRead))
			isNewSet |= bound.textures[slot] != _resources.textures[slot];
		for (const std::uint32_t slot : slotsOf(uses.buffersRead))
			isNewSet |= bound.buffers[slot] != _resources.buffers[slot];
		for (const std::uint32_t slot : slotsOf(uses.samplersRead))
			isNewSet |= bound.samplers[slot] != _resources.samplers[slot];
		for (const std::uint32_t slot : slotsOf(uses.storageBuffersUsed))
			isNewSet |= bound.storageBuffers[slot] != _resources.storageBuffers[slot];
		for (const std::uint32_t slot : slotsOf(uses.storageTexturesUsed))
			isNewSet |= bound.storageTextures[slot] != _resources.storageTextures[slot];
		if (!isNewSet && !isMoved)
			return true;

		if (isNewSet && !writeSet(binding, uses, layout))
			return false;

		// One offset for each constant buffer of the set, from the lowest binding.
		std::array<std::uint32_t, rhi::kMaxConstantBufferSlots> offsets{};
		std::uint32_t count = 0;
		for (const std::uint32_t slot : slotsOf(uses.constantsRead)) {
			offsets[count++] = _resources.constants[slot].offset;
			binding.resources.constants[slot] = _resources.constants[slot];
		}
		_functions.vkCmdBindDescriptorSets(handle(), binding.point, layout.layout, 0, 1, &binding.set, count, offsets.data());
		return true;
	}

	bool CommandList::writeSet(Binding& binding, const rhi::ShaderUses& uses, const PipelineLayout& layout)
	{
		// The GPU may still read the last one: a set that was bound is never written again.
		const VkDescriptorSet set = _recordings[_slot].descriptors->allocate(layout.set);
		if (set == VK_NULL_HANDLE)
			return false;

		// The writes point into the two other arrays, which must stay where they are until Vulkan has read them.
		constexpr std::size_t kMaxBuffers = rhi::kMaxConstantBufferSlots + rhi::kMaxTextureSlots + rhi::kMaxStorageSlots;
		constexpr std::size_t kMaxImages = rhi::kMaxTextureSlots + rhi::kMaxSamplerSlots + rhi::kMaxStorageSlots;
		std::array<VkDescriptorBufferInfo, kMaxBuffers> buffers{};
		std::array<VkDescriptorImageInfo, kMaxImages> images{};
		std::array<VkWriteDescriptorSet, kMaxBuffers + kMaxImages> writes{};
		std::uint32_t bufferCount = 0;
		std::uint32_t imageCount = 0;
		std::uint32_t count = 0;
		const auto add = [&](rhi::ShaderBindingKind kind, std::uint32_t slot) -> VkWriteDescriptorSet& {
			VkWriteDescriptorSet& write = writes[count++];
			write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			write.dstSet = set;
			write.dstBinding = rhi::spirvBinding(kind, slot);
			write.descriptorCount = 1;
			write.descriptorType = descriptorTypeOf(kind);
			return write;
		};
		const auto addBuffer = [&](rhi::ShaderBindingKind kind, std::uint32_t slot, const VkDescriptorBufferInfo& info) {
			buffers[bufferCount] = info;
			add(kind, slot).pBufferInfo = &buffers[bufferCount++];
		};
		const auto addImage = [&](rhi::ShaderBindingKind kind, std::uint32_t slot, const VkDescriptorImageInfo& info) {
			images[imageCount] = info;
			add(kind, slot).pImageInfo = &images[imageCount++];
		};

		// canUse() checked that they are all there. The layouts are those that the images must have at the draw.
		using rhi::ShaderBindingKind;
		Resources bound;
		for (const std::uint32_t slot : slotsOf(uses.constantsRead)) {
			// How much, from the offset.
			addBuffer(ShaderBindingKind::ConstantBuffer, slot, { _resources.constants[slot].page, 0, uses.constantSizes[slot] });
		}
		for (const std::uint32_t slot : slotsOf(uses.texturesRead)) {
			bound.textures[slot] = _resources.textures[slot];
			addImage(ShaderBindingKind::Texture, slot, { VK_NULL_HANDLE, _owner->texture(bound.textures[slot])->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL });
		}
		for (const std::uint32_t slot : slotsOf(uses.buffersRead)) {
			bound.buffers[slot] = _resources.buffers[slot];
			addBuffer(ShaderBindingKind::Buffer, slot, { _owner->buffer(bound.buffers[slot])->buffer, 0, VK_WHOLE_SIZE });
		}
		for (const std::uint32_t slot : slotsOf(uses.samplersRead)) {
			bound.samplers[slot] = _resources.samplers[slot];
			addImage(ShaderBindingKind::Sampler, slot, { _owner->sampler(bound.samplers[slot])->sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED });
		}
		for (const std::uint32_t slot : slotsOf(uses.storageBuffersUsed)) {
			bound.storageBuffers[slot] = _resources.storageBuffers[slot];
			addBuffer(ShaderBindingKind::StorageBuffer, slot, { _owner->buffer(bound.storageBuffers[slot])->buffer, 0, VK_WHOLE_SIZE });
		}
		for (const std::uint32_t slot : slotsOf(uses.storageTexturesUsed)) {
			const StorageTexture& storage = _resources.storageTextures[slot];
			bound.storageTextures[slot] = storage;
			addImage(ShaderBindingKind::StorageTexture, slot, { VK_NULL_HANDLE, _owner->texture(storage.texture)->levelViews[storage.level], VK_IMAGE_LAYOUT_GENERAL });
		}
		_functions.vkUpdateDescriptorSets(_device, count, writes.data(), 0, nullptr);
		binding.set = set;
		binding.layout = layout.set;
		binding.resources = bound;
		return true;
	}

	void CommandList::setVertexBuffer(rhi::BufferHandle handle)
	{
		if (!isGraphics("setVertexBuffer"))
			return;
		const Buffer* const buffer = _owner != nullptr ? _owner->buffer(handle) : nullptr;
		if (buffer == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Set of a null or destroyed vertex buffer (slot {}, generation {})", handle.index, handle.generation);
			return;
		}
		if (buffer->usage != rhi::BufferUsage::Vertex) {
			LATTICE_LOG_ERROR(Renderer, "Set of a buffer that is not a vertex buffer (slot {})", handle.index);
			return;
		}
		const VkDeviceSize start = 0;
		_functions.vkCmdBindVertexBuffers(this->handle(), kVertexBinding, 1, &buffer->buffer, &start);
		_vertices = { buffer->stride, buffer->stride != 0 ? static_cast<std::uint32_t>(buffer->size / buffer->stride) : 0 };
	}

	void CommandList::setIndexBuffer(rhi::BufferHandle handle)
	{
		if (!isGraphics("setIndexBuffer"))
			return;
		const Buffer* const buffer = _owner != nullptr ? _owner->buffer(handle) : nullptr;
		if (buffer == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Set of a null or destroyed index buffer (slot {}, generation {})", handle.index, handle.generation);
			return;
		}
		if (buffer->usage != rhi::BufferUsage::Index) {
			LATTICE_LOG_ERROR(Renderer, "Set of a buffer that is not an index buffer (slot {})", handle.index);
			return;
		}
		// createBuffer() accepts only indices of 2 or 4 bytes.
		_functions.vkCmdBindIndexBuffer(this->handle(), buffer->buffer, 0, buffer->stride == 2 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
		_indices = { buffer->stride, static_cast<std::uint32_t>(buffer->size / buffer->stride) };
	}

	void CommandList::setInstanceBuffer(rhi::BufferHandle handle)
	{
		if (!isGraphics("setInstanceBuffer"))
			return;
		const Buffer* const buffer = _owner != nullptr ? _owner->buffer(handle) : nullptr;
		if (buffer == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Set of a null or destroyed instance buffer (slot {}, generation {})", handle.index, handle.generation);
			return;
		}
		if ((buffer->usage != rhi::BufferUsage::Vertex && buffer->usage != rhi::BufferUsage::Storage) || buffer->stride == 0) {
			LATTICE_LOG_ERROR(Renderer, "Set of an instance buffer that is not a vertex or storage buffer with a stride (slot {})", handle.index);
			return;
		}
		const VkDeviceSize start = 0;
		_functions.vkCmdBindVertexBuffers(this->handle(), kInstanceBinding, 1, &buffer->buffer, &start);
		_instances = { buffer->stride, static_cast<std::uint32_t>(buffer->size / buffer->stride) };
		_instanceStorage = buffer->usage == rhi::BufferUsage::Storage ? handle : rhi::BufferHandle{};
	}

	bool CommandList::hasInstances(std::uint32_t instanceCount, std::uint32_t firstInstance) const
	{
		if (_pipeline->instanceStride == 0)
			return true;
		if (_instances.stride == 0) {
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: the pipeline reads an instance buffer, and no setInstanceBuffer set it");
			return false;
		}
		if (_instances.stride != _pipeline->instanceStride) {
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: an instance is {} bytes for the pipeline, and {} in the instance buffer", _pipeline->instanceStride, _instances.stride);
			return false;
		}
		// In 64 bits: the sum of two large 32-bit numbers would wrap around and pass the check.
		if (static_cast<std::uint64_t>(firstInstance) + instanceCount > _instances.count) {
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: {} instances from instance {}, the instance buffer has only {}", instanceCount, firstInstance, _instances.count);
			return false;
		}
		return true;
	}

	bool CommandList::prepareDraw()
	{
		checkStates(_pipeline->uses, false);
		if (!bindResources(_draws, _pipeline->uses, _pipeline->layout))
			return false;
		if (_pipeline->instanceStride != 0 && !_instanceStorage.isNull())
			checkState(_instanceStorage, { rhi::ResourceState::ShaderRead });
		if (_rendering != _target)
			beginRendering(_target, nullptr, false);
		return true;
	}

	void CommandList::draw(std::uint32_t vertexCount, std::uint32_t firstVertex)
	{
		if (!isGraphics("draw") || !canDraw())
			return;
		// SV_VertexID would start from firstVertex here, and from 0 on D3D12 (ADR-0027, section 4).
		if (!_pipeline->readsVertices && firstVertex != 0) {
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: it starts from vertex {}, it must be 0 for a pipeline that reads no vertex buffer", firstVertex);
			return;
		}
		// In 64 bits, as for the instances.
		if (_pipeline->readsVertices && static_cast<std::uint64_t>(firstVertex) + vertexCount > _vertices.count) {
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: {} vertices from vertex {}, the vertex buffer has only {}", vertexCount, firstVertex, _vertices.count);
			return;
		}
		// One instance: the vertices are drawn once.
		if (!hasInstances(1, 0))
			return;
		if (!prepareDraw())
			return;
		_functions.vkCmdDraw(handle(), vertexCount, 1, firstVertex, 0);
	}

	void CommandList::drawIndexed(std::uint32_t indexCount, std::uint32_t firstIndex, std::int32_t baseVertex, std::uint32_t instanceCount, std::uint32_t firstInstance)
	{
		if (!isGraphics("drawIndexed") || !canDraw())
			return;
		if (_indices.stride == 0) {
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: no index buffer is set");
			return;
		}
		// In 64 bits, as for the instances.
		if (static_cast<std::uint64_t>(firstIndex) + indexCount > _indices.count) {
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: {} indices from index {}, the index buffer has only {}", indexCount, firstIndex, _indices.count);
			return;
		}
		if (!hasInstances(instanceCount, firstInstance))
			return;
		// Nothing to draw is not a mistake.
		if (instanceCount == 0)
			return;
		if (!prepareDraw())
			return;
		// baseVertex is added to every index read.
		_functions.vkCmdDrawIndexed(handle(), indexCount, instanceCount, firstIndex, baseVertex, firstInstance);
	}

	void CommandList::drawIndexedIndirect(rhi::BufferHandle arguments, std::uint32_t offset, std::uint32_t maxDraws, rhi::BufferHandle count, std::uint32_t countOffset)
	{
		// Only the GPU knows the numbers: 0 instances from 0 checks the instance buffer, not its size.
		if (!isGraphics("drawIndexedIndirect") || !canDraw() || !hasInstances(0, 0))
			return;
		if (_indices.stride == 0) {
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: no index buffer is set");
			return;
		}
		if (maxDraws == 0)
			return;

		constexpr std::uint32_t kStride = sizeof(rhi::DrawIndexedArguments);
		const Buffer* const argumentsBuffer = argumentBuffer(arguments, offset, std::uint64_t{ maxDraws } * kStride, "Indirect draw");
		if (argumentsBuffer == nullptr)
			return;
		const Buffer* countBuffer = nullptr;
		if (!count.isNull()) {
			countBuffer = argumentBuffer(count, countOffset, sizeof(std::uint32_t), "Indirect draw count");
			if (countBuffer == nullptr)
				return;
		}
		if (!prepareDraw())
			return;
		checkState(arguments, { rhi::ResourceState::IndirectArgument });
		if (countBuffer == nullptr) {
			_functions.vkCmdDrawIndexedIndirect(handle(), argumentsBuffer->buffer, offset, maxDraws, kStride);
			return;
		}
		checkState(count, { rhi::ResourceState::IndirectArgument });
		_functions.vkCmdDrawIndexedIndirectCount(handle(), argumentsBuffer->buffer, offset, countBuffer->buffer, countOffset, maxDraws, kStride);
	}

	void CommandList::setComputePipeline(rhi::ComputePipelineHandle handle)
	{
		const ComputePipeline* const pipeline = _owner != nullptr ? _owner->computePipeline(handle) : nullptr;
		if (pipeline == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Set of a null or destroyed compute pipeline (slot {}, generation {})", handle.index, handle.generation);
			return;
		}
		_computePipeline = *pipeline;
		// Next to the pipeline of the draws, which stays.
		_functions.vkCmdBindPipeline(this->handle(), VK_PIPELINE_BIND_POINT_COMPUTE, pipeline->pipeline);
	}

	bool CommandList::canDispatch() const
	{
		if (!_computePipeline) {
			LATTICE_LOG_ERROR(Renderer, "Dispatch skipped: no compute pipeline is set");
			return false;
		}
		return canUse(_computePipeline->uses, "Dispatch");
	}

	bool CommandList::prepareDispatch()
	{
		checkStates(_computePipeline->uses, true);
		if (!bindResources(_dispatches, _computePipeline->uses, _computePipeline->layout))
			return false;
		endRendering();
		return true;
	}

	void CommandList::dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z)
	{
		if (!canDispatch())
			return;
		if (x > rhi::kMaxDispatchGroups || y > rhi::kMaxDispatchGroups || z > rhi::kMaxDispatchGroups) {
			LATTICE_LOG_ERROR(Renderer, "Dispatch skipped: {} x {} x {} groups, the most is {} in each direction", x, y, z, rhi::kMaxDispatchGroups);
			return;
		}
		// No work is not a mistake: a list computed by the engine may be empty.
		if (x == 0 || y == 0 || z == 0)
			return;
		if (!prepareDispatch())
			return;
		_functions.vkCmdDispatch(handle(), x, y, z);
	}

	void CommandList::dispatchIndirect(rhi::BufferHandle arguments, std::uint32_t offset)
	{
		if (!canDispatch())
			return;
		const Buffer* const buffer = argumentBuffer(arguments, offset, sizeof(rhi::DispatchArguments), "Indirect dispatch");
		if (buffer == nullptr || !prepareDispatch())
			return;
		checkState(arguments, { rhi::ResourceState::IndirectArgument });
		_functions.vkCmdDispatchIndirect(handle(), buffer->buffer, offset);
	}

	void CommandList::barrier(VkImage image, VkImageLayout before, VkImageLayout after)
	{
		endRendering();
		// Both sides are the writing of colours, also when the image comes from the screen or goes to it: the semaphores of the
		// frame wait at this stage.
		const auto useOf = [](VkImageLayout layout) {
			const bool isDrawn = layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
			return ImageUse{ layout, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
				isDrawn ? VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT : VK_ACCESS_2_NONE };
		};
		imageBarrier(_functions, handle(), image, VK_IMAGE_ASPECT_COLOR_BIT, useOf(before), useOf(after));
	}

	void CommandList::clear(VkImageView view, VkExtent2D size, const math::Vec4& color)
	{
		beginRendering({ view, VK_NULL_HANDLE, size }, &color, false);
	}

	void CommandList::clearDepth(rhi::TextureHandle texture)
	{
		if (!isGraphics("clearDepth"))
			return;
		const Texture* const resource = _owner != nullptr ? _owner->texture(texture) : nullptr;
		if (resource == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Depth clear of a null or destroyed texture (slot {}, generation {})", texture.index, texture.generation);
			return;
		}
		if (resource->usage != rhi::TextureUsage::DepthTarget) {
			LATTICE_LOG_ERROR(Renderer, "Depth clear of a texture that is not a depth target (slot {})", texture.index);
			return;
		}
		beginRendering({ VK_NULL_HANDLE, resource->view, resource->size }, nullptr, true);
	}

	void CommandList::beginRendering(const Targets& targets, const math::Vec4* color, bool clearsDepth)
	{
		endRendering();

		// Vulkan keeps the order of the draws inside a rendering, not from one to the next: D3D12 always does.
		// The depth is read by the test and written after it, before the pixel shader or after it: the driver chooses.
		constexpr VkPipelineStageFlags2 kDraws = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT
			| VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
		constexpr VkAccessFlags2 kWrites = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
		VkMemoryBarrier2 order{ VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
		order.srcStageMask = kDraws;
		order.srcAccessMask = kWrites;
		order.dstStageMask = kDraws;
		order.dstAccessMask = kWrites | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
		VkDependencyInfo dependency{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
		dependency.memoryBarrierCount = 1;
		dependency.pMemoryBarriers = &order;
		_functions.vkCmdPipelineBarrier2(handle(), &dependency);

		// The images we draw into, as OMSetRenderTargets.
		VkRenderingAttachmentInfo target{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
		target.imageView = targets.color;
		target.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		target.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;		// begin with what it holds...
		target.storeOp = VK_ATTACHMENT_STORE_OP_STORE;	// ...and keep the result
		if (color != nullptr) {
			target.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
			target.clearValue.color = { { color->x, color->y, color->z, color->w } };
		}

		VkRenderingAttachmentInfo depth{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
		depth.imageView = targets.depth;
		depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
		depth.loadOp = clearsDepth ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
		depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		depth.clearValue.depthStencil = { 0.0f, 0 };	// the farthest depth with reversed-Z (ADR-0019)

		VkRenderingInfo info{ VK_STRUCTURE_TYPE_RENDERING_INFO };
		info.renderArea = { { 0, 0 }, targets.size };
		info.layerCount = 1;
		info.colorAttachmentCount = targets.color != VK_NULL_HANDLE ? 1 : 0;
		info.pColorAttachments = &target;
		info.pDepthAttachment = targets.depth != VK_NULL_HANDLE ? &depth : nullptr;
		_functions.vkCmdBeginRendering(handle(), &info);
		_rendering = targets;
	}

	void CommandList::endRendering()
	{
		if (_rendering == Targets{})
			return;
		_functions.vkCmdEndRendering(handle());
		_rendering = {};
	}
}
