#include "Vulkan/CommandList.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <optional>

#include "Logging/Logger.h"
#include "Vulkan/Device.h"

namespace lattice::vulkan {
	namespace {
		/// What the GPU does with the colours of an image in this layout: nothing, unless we draw into it.
		VkAccessFlags2 accessOf(VkImageLayout layout)
		{
			return layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
				? VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
				: VK_ACCESS_2_NONE;
		}

		/// VK_IMAGE_LAYOUT_UNDEFINED: the state is not written yet (ADR-0027, section 12, steps 8 and 9).
		VkImageLayout layoutOf(rhi::ResourceState state)
		{
			switch (state) {
			case rhi::ResourceState::Present: return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
			case rhi::ResourceState::RenderTarget: return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
			default: return VK_IMAGE_LAYOUT_UNDEFINED;
			}
		}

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
		_target = VK_NULL_HANDLE;
		_targetSize = {};
		_targetFormat = rhi::Format::Unknown;
		_pipeline.reset();
		_vertices = {};
		_indices = {};
		_instances = {};
		_instanceStorage = {};
		_constants = {};
		_set = VK_NULL_HANDLE;
		_setLayout = VK_NULL_HANDLE;
		_boundConstants = {};
		_rendering = VK_NULL_HANDLE;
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
		if (_queue != rhi::QueueType::Graphics) {
			LATTICE_LOG_ERROR(Renderer, "Barrier ignored: a command list of the compute queue knows neither Present nor RenderTarget");
			return;
		}
		const VkImageLayout from = layoutOf(before);
		const VkImageLayout to = layoutOf(after);
		if (from == VK_IMAGE_LAYOUT_UNDEFINED || to == VK_IMAGE_LAYOUT_UNDEFINED) {
			LATTICE_LOG_ERROR(Renderer, "The Vulkan command list has no barrier from state {} to {} yet", static_cast<int>(before), static_cast<int>(after));
			return;
		}
		barrier(resource->image, from, to);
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

		const rhi::ReadbackHandle added = _owner->addReadback(*copy);
		_readbacks.push_back(added);
		return added;
	}

	const Buffer* CommandList::storageBuffer(rhi::BufferHandle handle, std::uint32_t offset, std::uint32_t size, std::string_view verb) const
	{
		const Buffer* const buffer = _owner != nullptr ? _owner->buffer(handle) : nullptr;
		if (buffer == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "{} of a null or destroyed buffer (slot {}, generation {})", verb, handle.index, handle.generation);
			return nullptr;
		}
		return rhi::canCopyPart(handle, buffer->usage, buffer->size, offset, size, verb) ? buffer : nullptr;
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
		if (!depth.isNull()) {
			LATTICE_LOG_ERROR(Renderer, "The Vulkan command list has no depth target yet (slot {})", depth.index);
			return;
		}
		const Texture* const resource = _owner != nullptr ? _owner->texture(target) : nullptr;
		if (resource == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Render target is a null or destroyed texture (slot {}, generation {})", target.index, target.generation);
			return;
		}
		// Only noted: the rendering begins with the first draw.
		_target = resource->view;
		_targetSize = resource->size;
		_targetFormat = resource->format;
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
		if (_pipeline->depthFormat != rhi::Format::Unknown) {
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: the pipeline has a depthFormat, and no depth target is set");
			return false;
		}
		if (!canUse(_pipeline->uses))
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
		_constants[slot] = { allocation->page, allocation->offset, size };
	}

	bool CommandList::canUse(const rhi::ShaderUses& uses) const
	{
		// Each round clears the lowest bit left: one round per slot used.
		for (std::uint32_t left = uses.constantsRead; left != 0; left &= left - 1) {
			const int slot = std::countr_zero(left);
			const std::uint32_t needed = uses.constantSizes[slot];
			if (_constants[slot].page == VK_NULL_HANDLE) {
				LATTICE_LOG_ERROR(Renderer, "Draw skipped: the pipeline reads b{}, and no setConstants set it", slot);
				return false;
			}
			if (_constants[slot].size < needed) {
				LATTICE_LOG_ERROR(Renderer, "Draw skipped: the pipeline reads {} bytes at b{}, setConstants set only {}", needed, slot, _constants[slot].size);
				return false;
			}
		}
		// The next steps of ADR-0027, section 12. Vulkan would read anything.
		const int others = std::popcount(uses.texturesRead) + std::popcount(uses.buffersRead) + std::popcount(uses.samplersRead)
			+ std::popcount(uses.storageBuffersUsed) + std::popcount(uses.storageTexturesUsed);
		if (others != 0) {
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: the shaders read {} textures, buffers or samplers, and the Vulkan command list cannot give them yet", others);
			return false;
		}
		return true;
	}

	bool CommandList::bindConstants()
	{
		const std::uint32_t read = _pipeline->uses.constantsRead;
		if (read == 0)
			return true;

		// A set names a page for each slot, not where the constants are in it: the offsets are given when the set is bound, so
		// that most draws need no new set. This is what "dynamic" means in the type of the descriptor.
		bool isNewSet = _setLayout != _pipeline->layout.set;
		bool isMoved = false;
		for (std::uint32_t left = read; left != 0; left &= left - 1) {
			const int slot = std::countr_zero(left);
			isNewSet |= _boundConstants[slot].page != _constants[slot].page;
			isMoved |= _boundConstants[slot].offset != _constants[slot].offset;
		}
		if (!isNewSet && !isMoved)
			return true;

		if (isNewSet) {
			// The GPU may still read the last one: a set that was bound is never written again.
			const VkDescriptorSet set = _recordings[_slot].descriptors->allocate(_pipeline->layout.set);
			if (set == VK_NULL_HANDLE)
				return false;
			std::array<VkDescriptorBufferInfo, rhi::kMaxConstantBufferSlots> pages{};
			std::array<VkWriteDescriptorSet, rhi::kMaxConstantBufferSlots> writes{};
			std::uint32_t count = 0;
			for (std::uint32_t left = read; left != 0; left &= left - 1) {
				const std::uint32_t slot = static_cast<std::uint32_t>(std::countr_zero(left));
				pages[count] = { _constants[slot].page, 0, _pipeline->uses.constantSizes[slot] };	// how much, from the offset
				VkWriteDescriptorSet& write = writes[count];
				write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
				write.dstSet = set;
				write.dstBinding = rhi::spirvBinding(rhi::ShaderBindingKind::ConstantBuffer, slot);
				write.descriptorCount = 1;
				write.descriptorType = descriptorTypeOf(rhi::ShaderBindingKind::ConstantBuffer);
				write.pBufferInfo = &pages[count];
				++count;
			}
			_functions.vkUpdateDescriptorSets(_device, count, writes.data(), 0, nullptr);
			_set = set;
			_setLayout = _pipeline->layout.set;
		}

		// One offset for each constant buffer of the set, from the lowest binding.
		std::array<std::uint32_t, rhi::kMaxConstantBufferSlots> offsets{};
		std::uint32_t count = 0;
		_boundConstants = {};
		for (std::uint32_t left = read; left != 0; left &= left - 1) {
			const int slot = std::countr_zero(left);
			offsets[count++] = _constants[slot].offset;
			_boundConstants[slot] = _constants[slot];
		}
		_functions.vkCmdBindDescriptorSets(handle(), VK_PIPELINE_BIND_POINT_GRAPHICS, _pipeline->layout.layout, 0, 1, &_set, count, offsets.data());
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
		if (!bindConstants())
			return false;
		if (_pipeline->instanceStride != 0 && !_instanceStorage.isNull())
			checkState(_instanceStorage, { rhi::ResourceState::ShaderRead });
		if (_rendering != _target)
			beginRendering(_target, _targetSize, nullptr);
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

	void CommandList::barrier(VkImage image, VkImageLayout before, VkImageLayout after)
	{
		endRendering();
		VkImageMemoryBarrier2 change{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
		// Who must have finished, and who must wait. Both are the writing of colours: also when the image comes from the
		// screen or goes to it, because the semaphores of the frame wait at this stage.
		change.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
		change.srcAccessMask = accessOf(before);
		change.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
		change.dstAccessMask = accessOf(after);
		change.oldLayout = before;
		change.newLayout = after;
		change.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;	// it stays in the same family
		change.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		change.image = image;
		change.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };	// the whole image: one mip, one layer

		VkDependencyInfo info{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
		info.imageMemoryBarrierCount = 1;
		info.pImageMemoryBarriers = &change;
		_functions.vkCmdPipelineBarrier2(handle(), &info);
	}

	void CommandList::clear(VkImageView view, VkExtent2D size, const math::Vec4& color)
	{
		beginRendering(view, size, &color);
	}

	void CommandList::beginRendering(VkImageView view, VkExtent2D size, const math::Vec4* color)
	{
		endRendering();

		// Vulkan keeps the order of the draws inside a rendering, not from one to the next: D3D12 always does.
		VkMemoryBarrier2 order{ VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
		order.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
		order.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
		order.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
		order.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
		VkDependencyInfo dependency{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
		dependency.memoryBarrierCount = 1;
		dependency.pMemoryBarriers = &order;
		_functions.vkCmdPipelineBarrier2(handle(), &dependency);

		// The image we draw into, as OMSetRenderTargets.
		VkRenderingAttachmentInfo target{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
		target.imageView = view;
		target.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		target.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;		// begin with what it holds...
		target.storeOp = VK_ATTACHMENT_STORE_OP_STORE;	// ...and keep the result
		if (color != nullptr) {
			target.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
			target.clearValue.color = { { color->x, color->y, color->z, color->w } };
		}

		VkRenderingInfo info{ VK_STRUCTURE_TYPE_RENDERING_INFO };
		info.renderArea = { { 0, 0 }, size };
		info.layerCount = 1;
		info.colorAttachmentCount = 1;
		info.pColorAttachments = &target;
		_functions.vkCmdBeginRendering(handle(), &info);
		_rendering = view;
	}

	void CommandList::endRendering()
	{
		if (_rendering == VK_NULL_HANDLE)
			return;
		_functions.vkCmdEndRendering(handle());
		_rendering = VK_NULL_HANDLE;
	}
}
