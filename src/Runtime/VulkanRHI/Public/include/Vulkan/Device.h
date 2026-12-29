#pragma once

/// @file
/// The Vulkan backend, as the engine sees it (ADR-0016, ADR-0027).

#include <array>
#include <cstdint>
#include <memory>

#include "RHI/Device.h"
#include "RHI/SwapChain.h"
#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"
#include "Vulkan/PhysicalDevice.h"
#include "Vulkan/Queue.h"
#include "Vulkan/Texture.h"

namespace lattice::vulkan {
	/// The rhi::Device of Vulkan: holds the instance, the graphics card and the connection with it.
	class Device final : public rhi::Device {
	public:
		/// Starts Vulkan and opens the best graphics card. Returns nullptr if it cannot; the reason is in the log.
		[[nodiscard]] static std::unique_ptr<Device> create();
		/// Waits for the GPU, then closes everything.
		~Device() override;

		/// Always Backend::Vulkan.
		[[nodiscard]] rhi::Backend backend() const noexcept override;
		[[nodiscard]] std::string_view adapterName() const noexcept override;
		void waitIdle() override;

		[[nodiscard]] std::uint64_t currentFrame() const override;
		[[nodiscard]] std::uint64_t completedFrame() const override;
		void beginFrame() override;
		void endFrame() override;

		// The versions of rhi::Device without an argument, which these two would hide.
		using rhi::Device::createCommandList;
		using rhi::Device::submit;
		[[nodiscard]] std::unique_ptr<rhi::CommandList> createCommandList(rhi::QueueType queue) override;
		rhi::SyncPoint submit(rhi::CommandList& list, std::initializer_list<rhi::SyncPoint> after) override;

		/// Must be destroyed before the device.
		[[nodiscard]] std::unique_ptr<rhi::SwapChain> createSwapChain(platform::Window& window) override;

		/// Gives a handle to an image, for the command lists. It stays the property of the caller, who must call
		/// removeTexture() before destroying it.
		[[nodiscard]] rhi::TextureHandle addTexture(const Texture& texture) { return _textures.add(texture); }
		void removeTexture(rhi::TextureHandle texture) { _textures.remove(texture); }

		/// The parts of the device, for what Vulkan code needs beyond the RHI.
		[[nodiscard]] const Instance& instance() const noexcept { return *_instance; }
		[[nodiscard]] const LogicalDevice& logicalDevice() const noexcept { return *_device; }
		[[nodiscard]] const PhysicalDevice& card() const noexcept { return _card; }
		[[nodiscard]] Queue& queue(rhi::QueueType type) const noexcept;

		// What follows is not written yet: DeviceNotYet.cpp says so in the log. Each step of ADR-0027, section 12, takes
		// some out of there.

		[[nodiscard]] rhi::BufferHandle createBuffer(const rhi::BufferDesc& desc) override;
		[[nodiscard]] bool writeBuffer(rhi::BufferHandle buffer, std::uint64_t offset, const void* data, std::uint64_t size) override;
		void destroy(rhi::BufferHandle buffer) override;
		[[nodiscard]] rhi::PipelineHandle createPipeline(const rhi::PipelineDesc& desc) override;
		void destroy(rhi::PipelineHandle pipeline) override;
		[[nodiscard]] rhi::ComputePipelineHandle createComputePipeline(const rhi::ComputePipelineDesc& desc) override;
		void destroy(rhi::ComputePipelineHandle pipeline) override;
		[[nodiscard]] rhi::TextureHandle createTexture(const rhi::TextureDesc& desc) override;
		void destroy(rhi::TextureHandle texture) override;
		[[nodiscard]] rhi::SamplerHandle createSampler(const rhi::SamplerDesc& desc) override;
		[[nodiscard]] const rhi::SamplerDesc* samplerDesc(rhi::SamplerHandle sampler) const override;
		[[nodiscard]] std::optional<rhi::ReadbackData> takeReadback(rhi::ReadbackHandle readback) override;
		void destroy(rhi::ReadbackHandle readback) override;

	private:
		// Empty: create() fills it.
		Device() = default;

		// Destroyed from the last one to the first: the connection with the card goes before the instance.
		std::unique_ptr<Instance> _instance;
		PhysicalDevice _card;
		std::unique_ptr<LogicalDevice> _device;
		std::unique_ptr<Queue> _graphics;
		std::unique_ptr<Queue> _compute;
		Textures _textures;

		/// Where a frame ends: the GPU has finished it once both queues have reached these lists.
		struct FrameEnd {
			std::uint64_t number{ 0 };		// 0: none yet
			std::uint64_t graphics{ 0 };	// the last list of each queue
			std::uint64_t compute{ 0 };
		};
		std::array<FrameEnd, rhi::kFramesInFlight> _ends;	// of the last frames: beginFrame() waits for the ones before
		std::uint32_t _slot{ 0 };		// the place of the current frame in _ends
		std::uint64_t _frame{ 1 };		// the number of the frame being prepared
	};
}
