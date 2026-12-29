#include "Vulkan/CommandList.h"

#include "Logging/Logger.h"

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
	}

	std::unique_ptr<CommandList> CommandList::create(const Instance& instance, const LogicalDevice& device, std::uint32_t family,
		rhi::QueueType queue, const Textures* textures)
	{
		std::unique_ptr<CommandList> list(new CommandList());
		list->_functions = instance.functions();
		list->_device = device.handle();
		list->_queue = queue;
		list->_textures = textures;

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
		}

		return list;
	}

	CommandList::~CommandList()
	{
		for (const Recording& recording : _recordings) {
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

		VkCommandBufferBeginInfo info{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
		info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;	// sent once, then written again
		const VkResult begun = _functions.vkBeginCommandBuffer(handle(), &info);
		if (begun != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not open a Vulkan command buffer (VkResult {})", static_cast<int>(begun));
		}
	}

	void CommandList::end()
	{
		// The commands give no result: what went wrong since begin() is said here.
		const VkResult result = _functions.vkEndCommandBuffer(handle());
		if (result != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not close a Vulkan command buffer (VkResult {})", static_cast<int>(result));
		}
	}

	void CommandList::barrier(rhi::TextureHandle texture, rhi::ResourceState before, rhi::ResourceState after)
	{
		const Texture* const resource = _textures != nullptr ? _textures->get(texture) : nullptr;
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
		if (_queue != rhi::QueueType::Graphics) {
			LATTICE_LOG_ERROR(Renderer, "clearRenderTarget ignored: a command list of the compute queue cannot draw");
			return;
		}
		const Texture* const resource = _textures != nullptr ? _textures->get(target) : nullptr;
		if (resource == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "Clear of a null or destroyed texture (slot {}, generation {})", target.index, target.generation);
			return;
		}
		clear(resource->view, resource->size, color);
	}

	void CommandList::barrier(VkImage image, VkImageLayout before, VkImageLayout after)
	{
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
		// The image we draw into, as OMSetRenderTargets. Vulkan clears it when the rendering begins.
		VkRenderingAttachmentInfo target{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
		target.imageView = view;
		target.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		target.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;	// begin with this color...
		target.storeOp = VK_ATTACHMENT_STORE_OP_STORE;	// ...and keep the result
		target.clearValue.color = { { color.x, color.y, color.z, color.w } };

		VkRenderingInfo info{ VK_STRUCTURE_TYPE_RENDERING_INFO };
		info.renderArea = { { 0, 0 }, size };
		info.layerCount = 1;
		info.colorAttachmentCount = 1;
		info.pColorAttachments = &target;
		_functions.vkCmdBeginRendering(handle(), &info);
		// The draws will come here.
		_functions.vkCmdEndRendering(handle());
	}
}
