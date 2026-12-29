#pragma once

/// @file
/// The barriers on the images of Vulkan. For the Vulkan backend only.

#include <optional>

#include "RHI/CommandList.h"
#include "Vulkan/Functions.h"

namespace lattice::vulkan {
	/// One side of a barrier on an image: its layout, which parts of the GPU use it (stages) and how (accesses).
	struct ImageUse {
		VkImageLayout layout{ VK_IMAGE_LAYOUT_UNDEFINED };
		VkPipelineStageFlags2 stages{ VK_PIPELINE_STAGE_2_NONE };
		VkAccessFlags2 accesses{ VK_ACCESS_2_NONE };
	};
	/// What a state of the RHI is for a texture. Nothing for the states that only a buffer can have.
	[[nodiscard]] std::optional<ImageUse> imageUseOf(rhi::ResourceState state);

	/// Changes the layout of a whole image, all its levels and layers. after waits for before.
	/// @param before With the layout UNDEFINED, what the image holds is lost.
	void imageBarrier(const Functions& functions, VkCommandBuffer commands, VkImage image, VkImageAspectFlags aspect,
		const ImageUse& before, const ImageUse& after);
}
