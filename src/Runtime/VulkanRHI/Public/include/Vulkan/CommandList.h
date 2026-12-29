#pragma once

/// @file
/// The commands sent to the graphics card (ADR-0027, section 7).

#include <array>
#include <cstdint>
#include <memory>

#include "Math/Vector.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"
#include "Vulkan/Texture.h"

namespace lattice::vulkan {
	/// A list of commands, written in full, then sent to a queue at once. As a command list of D3D12 with its allocator:
	/// Vulkan calls them a command buffer and its pool.
	class CommandList final : public rhi::CommandList {
	public:
		/// Creates a list for the queues of a family (PhysicalDevice::families): it can only be sent to one of them.
		/// Returns nullptr if it cannot; the reason is in the log.
		/// @param queue What queue() answers. The family alone does not say it: some cards have only one.
		/// @param textures Where to find the textures of the RHI, which must live longer than the list. nullptr: it knows none.
		[[nodiscard]] static std::unique_ptr<CommandList> create(const Instance& instance, const LogicalDevice& device, std::uint32_t family,
			rhi::QueueType queue = rhi::QueueType::Graphics, const Textures* textures = nullptr);
		/// Destroys it. The GPU must have finished it; the device must still be there.
		~CommandList() override;
		// Not copied: two objects would destroy the same pools.
		CommandList(const CommandList&) = delete;
		CommandList& operator=(const CommandList&) = delete;

		/// Starts recording, once per frame at most: the GPU can still read what the frame before recorded, and
		/// Device::beginFrame() only waits for the one kFramesInFlight frames ago, whose commands are forgotten here.
		void begin() override;
		/// Stops recording. The list can then be sent, once.
		void end() override;

		/// Between Present and RenderTarget only, for now.
		void barrier(rhi::TextureHandle texture, rhi::ResourceState before, rhi::ResourceState after) override;
		/// The texture must be in the state RenderTarget.
		void clearRenderTarget(rhi::TextureHandle target, const math::Vec4& color) override;

		/// Changes the layout of a swap chain image, which says what it is ready for. The layouts we use: UNDEFINED (what
		/// it holds is lost), COLOR_ATTACHMENT_OPTIMAL (we draw into it) and PRESENT_SRC_KHR (it can be shown).
		/// As a barrier of D3D12, before must be its real layout, or UNDEFINED.
		void barrier(VkImage image, VkImageLayout before, VkImageLayout after);
		/// Fills an image with a color: x, y, z, w are red, green, blue, alpha, each from 0 to 1, in linear colours.
		/// The image must be in the layout COLOR_ATTACHMENT_OPTIMAL. size is that of the image, in pixels.
		void clear(VkImageView view, VkExtent2D size, const math::Vec4& color);

		/// The queue it must be sent to.
		[[nodiscard]] rhi::QueueType queue() const noexcept { return _queue; }
		/// What Vulkan asks for in its functions: the last recording. It stays the property of this object, and begin()
		/// changes it.
		[[nodiscard]] VkCommandBuffer handle() const noexcept { return _recordings[_slot].commands; }

		// What follows is not written yet: CommandListNotYet.cpp says so in the log. Each step of ADR-0027, section 12,
		// takes some out of there.
		void barrier(rhi::BufferHandle buffer, rhi::ResourceState before, rhi::ResourceState after) override;
		void clearDepth(rhi::TextureHandle texture) override;
		void setRenderTarget(rhi::TextureHandle target, rhi::TextureHandle depth) override;
		void setViewport(const rhi::Viewport& viewport) override;
		void setScissor(const rhi::Rect& rect) override;
		void setPipeline(rhi::PipelineHandle pipeline) override;
		void setVertexBuffer(rhi::BufferHandle buffer) override;
		void setIndexBuffer(rhi::BufferHandle buffer) override;
		void setInstanceBuffer(rhi::BufferHandle buffer) override;
		void setConstants(std::uint32_t slot, const void* data, std::uint32_t size) override;
		void setTexture(std::uint32_t slot, rhi::TextureHandle texture) override;
		void setBuffer(std::uint32_t slot, rhi::BufferHandle buffer) override;
		void setStorageBuffer(std::uint32_t slot, rhi::BufferHandle buffer) override;
		void setSampler(std::uint32_t slot, rhi::SamplerHandle sampler) override;
		void draw(std::uint32_t vertexCount, std::uint32_t firstVertex) override;
		void drawIndexed(std::uint32_t indexCount, std::uint32_t firstIndex, std::int32_t baseVertex, std::uint32_t instanceCount, std::uint32_t firstInstance) override;
		void drawIndexedIndirect(rhi::BufferHandle arguments, std::uint32_t offset, std::uint32_t maxDraws, rhi::BufferHandle count, std::uint32_t countOffset) override;
		void setStorageTexture(std::uint32_t slot, rhi::TextureHandle texture, std::uint32_t level) override;
		void setComputePipeline(rhi::ComputePipelineHandle pipeline) override;
		void dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) override;
		void dispatchIndirect(rhi::BufferHandle arguments, std::uint32_t offset) override;
		[[nodiscard]] rhi::ReadbackHandle readTexture(rhi::TextureHandle texture, std::uint32_t level) override;
		void updateBuffer(rhi::BufferHandle buffer, std::uint32_t offset, const void* data, std::uint32_t size) override;
		[[nodiscard]] rhi::ReadbackHandle readBuffer(rhi::BufferHandle buffer, std::uint32_t offset, std::uint32_t size) override;

	private:
		// Empty: create() fills it. The destructor also runs when create() stops halfway.
		CommandList() = default;

		struct Recording {
			VkCommandPool pool{ VK_NULL_HANDLE };			// the memory of the commands
			VkCommandBuffer commands{ VK_NULL_HANDLE };		// belongs to pool, and goes with it
		};

		Functions _functions;
		VkDevice _device{ VK_NULL_HANDLE };		// not ours: the pools are destroyed with it
		// One is written while the GPU reads the other.
		std::array<Recording, rhi::kFramesInFlight> _recordings;
		std::uint32_t _slot{ 0 };				// the last one written
		rhi::QueueType _queue{ rhi::QueueType::Graphics };
		const Textures* _textures{ nullptr };	// those of the device
	};
}
