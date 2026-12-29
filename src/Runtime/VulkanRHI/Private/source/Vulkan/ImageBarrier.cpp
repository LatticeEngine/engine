#include "Vulkan/ImageBarrier.h"

namespace lattice::vulkan {
	std::optional<ImageUse> imageUseOf(rhi::ResourceState state)
	{
		switch (state) {
		case rhi::ResourceState::Present:
			// Nobody uses it, but the semaphores of the frame wait at this stage: the change must come after one and before the other.
			return ImageUse{ VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE };
		case rhi::ResourceState::RenderTarget:
			return ImageUse{ VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
				VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT };
		case rhi::ResourceState::DepthWrite:	// tested before or after the pixel shader
			return ImageUse{ VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
				VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT };
		case rhi::ResourceState::CopySource:
			return ImageUse{ VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT };
		case rhi::ResourceState::ShaderRead:
			return ImageUse{ VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
				VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT };
		case rhi::ResourceState::ComputeRead:
			return ImageUse{ VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT };
		case rhi::ResourceState::ShaderWrite:
			return ImageUse{ VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT };
		case rhi::ResourceState::CopyDest:	// only updateBuffer writes with a copy
		case rhi::ResourceState::IndirectArgument:
			break;
		}
		return std::nullopt;
	}

	void imageBarrier(const Functions& functions, VkCommandBuffer commands, VkImage image, VkImageAspectFlags aspect,
		const ImageUse& before, const ImageUse& after)
	{
			VkImageMemoryBarrier2 change{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
		change.srcStageMask = before.stages;	// who must have finished...
		change.srcAccessMask = before.accesses;
		change.dstStageMask = after.stages;		// ...and who must wait
		change.dstAccessMask = after.accesses;
		change.oldLayout = before.layout;
		change.newLayout = after.layout;
		change.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;	// it stays in the same family
		change.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		change.image = image;
		change.subresourceRange = { aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS };
		VkDependencyInfo info{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
		info.imageMemoryBarrierCount = 1;
		info.pImageMemoryBarriers = &change;
		functions.vkCmdPipelineBarrier2(commands, &info);
	}
}
