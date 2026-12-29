#pragma once

/// @file
/// What a rhi::TextureHandle stands for in the Vulkan backend.

#include <cstdint>
#include <optional>
#include <vector>

#include "RHI/Format.h"
#include "RHI/Handle.h"
#include "RHI/Pool.h"
#include "RHI/Texture.h"
#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"
#include "Vulkan/MemoryAllocator.h"
#include "Vulkan/PhysicalDevice.h"

namespace lattice::vulkan {
	/// An image of the graphics card. The device owns those of makeTexture(), and a swap chain its own.
	struct Texture {
		VkImage image{ VK_NULL_HANDLE };		///< the pixels
		VkImageView view{ VK_NULL_HANDLE };		///< to draw into it, or to read all of it: a cube is seen as a cube
		VkExtent2D size{};						///< in pixels
		rhi::Format format{ rhi::Format::Unknown };	///< that a pipeline must match
		Allocation allocation;					///< its memory; empty for an image of a swap chain
		rhi::TextureUsage usage{ rhi::TextureUsage::RenderTarget };	///< what it was created for
		bool ownedByDevice{ false };			///< made by makeTexture(); false for an image of a swap chain
		std::uint32_t levelCount{ 1 };			///< the full image, and its mipmaps
		bool canBeCopied{ true };				///< false for the images of a window whose driver refuses it
		bool isCube{ false };					///< six faces, which shaders read by a direction
		/// One for each level of a storage texture, to write it: a compute shader writes one level at a time, of all the faces
		/// of a cube. Empty for the others.
		std::vector<VkImageView> levelViews;
	};

	/// What Vulkan can do with a texture of this usage.
	[[nodiscard]] VkImageUsageFlags imageUsageOf(rhi::TextureUsage usage);
	/// The part of an image that holds something, for its views and its barriers: its colours or its depth.
	[[nodiscard]] VkImageAspectFlags aspectOf(rhi::Format format);

	/// Creates an image with its memory and its views. Its pixels have no defined value. Nothing if Vulkan
	/// refuses; the reason is in the log. destroyTexture() must follow, in the end.
	/// @pre rhi::isValid(desc).
	[[nodiscard]] std::optional<Texture> makeTexture(const Instance& instance, const PhysicalDevice& card, const LogicalDevice& device, MemoryAllocator& memory,
		const rhi::TextureDesc& desc);
	/// Destroys a texture of makeTexture() at once, and gives its memory back. The GPU must be done with it.
	void destroyTexture(const Instance& instance, const LogicalDevice& device, MemoryAllocator& memory, const Texture& texture);

	/// Where one level of a texture is in a staging buffer, and how large it is there.
	struct LevelLayout {
		std::uint64_t offset{ 0 };		///< of its first byte, from the start of the buffer
		std::uint32_t width{ 0 };		///< in pixels
		std::uint32_t height{ 0 };		///< in pixels
		std::uint32_t rowSize{ 0 };		///< in bytes; a row of blocks for a compressed format
		std::uint32_t rowCount{ 0 };	///< how many rows, of pixels or of blocks
	};
	/// How the levels of a texture follow each other in a staging buffer, from the largest, with nothing between them.
	[[nodiscard]] std::vector<LevelLayout> levelLayoutsOf(rhi::Format format, VkExtent2D size, std::uint32_t levelCount);

	/// The textures of a device, found by their handle.
	using Textures = rhi::Pool<rhi::TextureTag, Texture>;
}
