#include "Vulkan/Texture.h"

#include <algorithm>

#include "Logging/Logger.h"
#include "Vulkan/Format.h"

namespace lattice::vulkan {
	VkImageUsageFlags imageUsageOf(rhi::TextureUsage usage)
	{
		// Every texture can be read, by a shader or by readTexture().
		constexpr VkImageUsageFlags kReads = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
		switch (usage) {
		case rhi::TextureUsage::DepthTarget: return kReads | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
		case rhi::TextureUsage::Sampled: return kReads | VK_IMAGE_USAGE_TRANSFER_DST_BIT;		// a copy fills it
		case rhi::TextureUsage::RenderTarget: return kReads | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
		case rhi::TextureUsage::Storage: return kReads | VK_IMAGE_USAGE_STORAGE_BIT;
		}
		return kReads;
	}

	VkImageAspectFlags aspectOf(rhi::Format format)
	{
		return format == rhi::Format::D32Float ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
	}

	std::vector<LevelLayout> levelLayoutsOf(rhi::Format format, VkExtent2D size, std::uint32_t levelCount)
	{
		const std::uint32_t block = rhi::blockSize(format);	// 0: not compressed
		std::vector<LevelLayout> layouts(levelCount);
		std::uint64_t offset = 0;
		for (std::uint32_t level = 0; level < levelCount; ++level) {
			LevelLayout& layout = layouts[level];
			layout.offset = offset;
			layout.width = std::max(1u, size.width >> level);
			layout.height = std::max(1u, size.height >> level);
			// A block of 4x4 pixels that is only partly used is stored whole.
			layout.rowSize = block != 0 ? (layout.width + 3) / 4 * block : layout.width * rhi::bytesPerPixel(format);
			layout.rowCount = block != 0 ? (layout.height + 3) / 4 : layout.height;
			offset += std::uint64_t{ layout.rowSize } * layout.rowCount;
		}
		return layouts;
	}

	std::optional<Texture> makeTexture(const Instance& instance, const PhysicalDevice& card, const LogicalDevice& device, MemoryAllocator& memory,
		const rhi::TextureDesc& desc)
	{
		const Functions& functions = instance.functions();

		// First the image, which has no memory: only a size, a format and a use.
		VkImageCreateInfo info{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
		info.imageType = VK_IMAGE_TYPE_2D;
		info.format = toVulkan(desc.format);
		info.extent = { desc.width, desc.height, 1 };
		// A sampled texture has the levels it is given, a storage one those it asks for.
		info.mipLevels = desc.usage == rhi::TextureUsage::Storage ? desc.levelCount : std::max(1u, static_cast<std::uint32_t>(desc.levels.size()));
		info.arrayLayers = desc.isCube ? 6 : 1;
		info.flags = desc.isCube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
		info.samples = VK_SAMPLE_COUNT_1_BIT;
		info.tiling = VK_IMAGE_TILING_OPTIMAL;			// the card orders the pixels as it likes, not in rows
		info.usage = imageUsageOf(desc.usage);
		info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;	// it holds nothing yet
		// Both queues use it without saying so, as a buffer.
		const std::uint32_t families[] = { card.families.graphics, card.families.compute };
		if (families[0] != families[1]) {
			info.sharingMode = VK_SHARING_MODE_CONCURRENT;
			info.queueFamilyIndexCount = 2;
			info.pQueueFamilyIndices = families;
		}

		Texture texture;
		texture.size = { desc.width, desc.height };
		texture.format = desc.format;
		texture.usage = desc.usage;
		texture.ownedByDevice = true;
		texture.levelCount = info.mipLevels;
		texture.isCube = desc.isCube;
		const VkResult created = functions.vkCreateImage(device.handle(), &info, nullptr, &texture.image);
		if (created != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not create a Vulkan image of {}x{} (VkResult {})", desc.width, desc.height, static_cast<int>(created));
			return std::nullopt;
		}

		// Then a place for it: only Vulkan knows how large and how aligned it must be.
		VkMemoryRequirements requirements{};
		functions.vkGetImageMemoryRequirements(device.handle(), texture.image, &requirements);
		const std::optional<Allocation> allocation = memory.allocate(requirements, MemoryUse::Gpu, MemoryContent::Texture);
		if (!allocation) {
			functions.vkDestroyImage(device.handle(), texture.image, nullptr);
			return std::nullopt;	// the allocator logged why
		}
		texture.allocation = *allocation;
		const VkResult bound = functions.vkBindImageMemory(device.handle(), texture.image, allocation->memory, allocation->offset);
		if (bound != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Could not give its memory to a Vulkan image (VkResult {})", static_cast<int>(bound));
			destroyTexture(instance, device, memory, texture);
			return std::nullopt;
		}

		// Then how to look at it. Last: Vulkan refuses a view of an image that has no memory.
		VkImageViewCreateInfo view{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
		view.image = texture.image;
		view.viewType = desc.isCube ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D;
		view.format = info.format;
		view.subresourceRange = { aspectOf(desc.format), 0, info.mipLevels, 0, info.arrayLayers };
		const auto addView = [&](VkImageView& added) {
			const VkResult seen = functions.vkCreateImageView(device.handle(), &view, nullptr, &added);
			if (seen == VK_SUCCESS)
				return true;
			LATTICE_LOG_ERROR(Renderer, "Could not create the view of a Vulkan image (VkResult {})", static_cast<int>(seen));
			added = VK_NULL_HANDLE;	// Vulkan does not say what it leaves there
			return false;
		};
		bool hasViews = addView(texture.view);
		if (desc.usage == rhi::TextureUsage::Storage) {
			// A shader writes the faces of a cube as six images: a RWTexture2DArray.
			view.viewType = desc.isCube ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
			view.subresourceRange.levelCount = 1;
			for (std::uint32_t level = 0; hasViews && level < info.mipLevels; ++level) {
				view.subresourceRange.baseMipLevel = level;
				hasViews = addView(texture.levelViews.emplace_back());
			}
		}
		if (!hasViews) {
			destroyTexture(instance, device, memory, texture);
			return std::nullopt;
		}
		return texture;
	}

	void destroyTexture(const Instance& instance, const LogicalDevice& device, MemoryAllocator& memory, const Texture& texture)
	{
		// From the last one made to the first. The memory last: another texture can take the place at once.
		const Functions& functions = instance.functions();
		for (const VkImageView level : texture.levelViews)
			functions.vkDestroyImageView(device.handle(), level, nullptr);
		functions.vkDestroyImageView(device.handle(), texture.view, nullptr);
		functions.vkDestroyImage(device.handle(), texture.image, nullptr);
		memory.release(texture.allocation);
	}
}
