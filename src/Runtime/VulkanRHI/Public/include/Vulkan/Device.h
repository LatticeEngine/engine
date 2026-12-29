#pragma once

/// @file
/// The Vulkan backend, as the engine sees it (ADR-0016, ADR-0027).

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "RHI/BufferStates.h"
#include "RHI/Device.h"
#include "RHI/SwapChain.h"
#include "Vulkan/Buffer.h"
#include "Vulkan/ConstantAllocator.h"
#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"
#include "Vulkan/MemoryAllocator.h"
#include "Vulkan/PhysicalDevice.h"
#include "Vulkan/Pipeline.h"
#include "Vulkan/Queue.h"
#include "Vulkan/Readback.h"
#include "Vulkan/Sampler.h"
#include "Vulkan/Texture.h"
#include "Vulkan/Uploader.h"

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

		/// In the memory of the card.
		[[nodiscard]] rhi::BufferHandle createBuffer(const rhi::BufferDesc& desc) override;
		[[nodiscard]] bool writeBuffer(rhi::BufferHandle buffer, std::uint64_t offset, const void* data, std::uint64_t size) override;
		void destroy(rhi::BufferHandle buffer) override;
		/// What a handle stands for: nullptr once the buffer is really destroyed.
		[[nodiscard]] const Buffer* buffer(rhi::BufferHandle handle) const { return _buffers.get(handle); }

		[[nodiscard]] std::optional<rhi::ReadbackData> takeReadback(rhi::ReadbackHandle readback) override;
		void destroy(rhi::ReadbackHandle readback) override;
		[[nodiscard]] rhi::PipelineHandle createPipeline(const rhi::PipelineDesc& desc) override;
		void destroy(rhi::PipelineHandle pipeline) override;
		/// What a handle stands for: nullptr once the pipeline is really destroyed.
		[[nodiscard]] const Pipeline* pipeline(rhi::PipelineHandle handle) const { return _pipelines.get(handle); }

		[[nodiscard]] rhi::ComputePipelineHandle createComputePipeline(const rhi::ComputePipelineDesc& desc) override;
		void destroy(rhi::ComputePipelineHandle pipeline) override;
		/// What a handle stands for: nullptr once the pipeline is really destroyed.
		[[nodiscard]] const ComputePipeline* computePipeline(rhi::ComputePipelineHandle handle) const { return _computePipelines.get(handle); }

		/// Keeps a copy that a command list has just recorded, and gives its handle. The device destroys it.
		[[nodiscard]] rhi::ReadbackHandle addReadback(const Readback& copy) { return _readbacks.add(copy); }

		[[nodiscard]] rhi::TextureHandle createTexture(const rhi::TextureDesc& desc) override;
		void destroy(rhi::TextureHandle texture) override;
		/// Gives a handle to an image, for the command lists. It stays the property of the caller, who must call
		/// removeTexture() before destroying it.
		[[nodiscard]] rhi::TextureHandle addTexture(const Texture& texture) { return _textures.add(texture); }
		[[nodiscard]] const Texture* texture(rhi::TextureHandle handle) const { return _textures.get(handle); }
		void removeTexture(rhi::TextureHandle texture) { _textures.remove(texture); }

		/// The device keeps its samplers until its end: there are only a few.
		[[nodiscard]] rhi::SamplerHandle createSampler(const rhi::SamplerDesc& desc) override;
		[[nodiscard]] const rhi::SamplerDesc* samplerDesc(rhi::SamplerHandle sampler) const override;
		[[nodiscard]] const Sampler* sampler(rhi::SamplerHandle handle) const { return _samplers.get(handle); }

		/// The parts of the device, for what Vulkan code needs beyond the RHI.
		[[nodiscard]] const Instance& instance() const noexcept { return *_instance; }
		[[nodiscard]] const LogicalDevice& logicalDevice() const noexcept { return *_device; }
		[[nodiscard]] const PhysicalDevice& card() const noexcept { return _card; }
		[[nodiscard]] Queue& queue(rhi::QueueType type) const noexcept;
		[[nodiscard]] MemoryAllocator& memory() const noexcept { return *_memory; }
		/// The memory of the constants of the current frame.
		[[nodiscard]] ConstantAllocator& constants() const noexcept { return *_constants; }
		/// Where the submitted lists leave the storage buffers. Debug builds only.
		[[nodiscard]] const rhi::BufferStates& bufferStates() const noexcept { return _bufferStates; }

	private:
		// Empty: create() fills it.
		Device() = default;

		/// Destroys what destroy() was given, once the GPU has finished with it.
		void releaseCompleted();
		void removeBuffer(rhi::BufferHandle handle);
		void removeReadback(rhi::ReadbackHandle handle);
		void removePipeline(rhi::PipelineHandle handle);
		void removeComputePipeline(rhi::ComputePipelineHandle handle);
		/// The name of an object of Vulkan, for the validation layer and RenderDoc. Nothing without the layer.
		void setName(VkObjectType type, std::uint64_t object, std::string_view name) const;
		/// Sends the copies that wait, if any: what is sent next can use what they fill.
		void flushUploads();

		/// A destroyed resource that the GPU may still use, until it has finished a frame (ADR-0016, section 3).
		template<typename Tag>
		struct Pending {
			rhi::Handle<Tag> handle;
			std::uint64_t frame;
		};

		// Destroyed from the last one to the first: the connection with the card goes before the instance.
		std::unique_ptr<Instance> _instance;
		PhysicalDevice _card;
		std::unique_ptr<LogicalDevice> _device;
		std::unique_ptr<MemoryAllocator> _memory;
		std::unique_ptr<Queue> _graphics;
		std::unique_ptr<Queue> _compute;
		std::unique_ptr<Uploader> _uploader;
		std::unique_ptr<ConstantAllocator> _constants;
		std::uint64_t _lastUpload{ 0 };	// the last list of the uploader, on _graphics; 0: none
		Textures _textures;
		Buffers _buffers;
		Readbacks _readbacks;
		Pipelines _pipelines;
		ComputePipelines _computePipelines;
		Samplers _samplers;
		std::vector<rhi::SamplerHandle> _samplerHandles;	// all of them, to find the one of a description
		std::vector<Pending<rhi::BufferTag>> _pendingBuffers;
		std::vector<Pending<rhi::ReadbackTag>> _pendingReadbacks;
		std::vector<Pending<rhi::PipelineTag>> _pendingPipelines;
		std::vector<Pending<rhi::ComputePipelineTag>> _pendingComputePipelines;
		std::vector<Pending<rhi::TextureTag>> _pendingTextures;
		rhi::BufferStates _bufferStates;	// of the storage buffers; Debug builds only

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
