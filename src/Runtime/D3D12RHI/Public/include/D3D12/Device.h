#pragma once

/// @file
/// The Direct3D 12 device: adapter, device and queues (ADR-0016, step 2; ADR-0022, section 7).

#include <string>
#include <string_view>
#include <memory>
#include <cstdint>
#include <initializer_list>
#include <array>
#include <map>
#include <optional>
#include <span>
#include <vector>

// DirectX includes
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include "RHI/BufferStates.h"
#include "RHI/Device.h"
#include "RHI/Handle.h"
#include "RHI/Pool.h"
#include "D3D12/Buffer.h"
#include "D3D12/ConstantAllocator.h"
#include "D3D12/DescriptorHeaps.h"
#include "D3D12/Pipeline.h"
#include "D3D12/Queue.h"
#include "D3D12/Readback.h"
#include "D3D12/Sampler.h"
#include "D3D12/Texture.h"
#include "D3D12/Uploader.h"

namespace lattice::d3d12 {
	/// The RHI device of the Direct3D 12 backend. Created by createDevice() through create(),
	/// never directly.
	///
	/// Runs on the most powerful hardware adapter that supports feature level 12_0. In debug
	/// builds, the D3D12 debug layer is on (ADR-0016, section 7).
	class Device final : public rhi::Device
	{
	public:
		/// How many depth targets can exist at once: the size of the heap of their views. One more
		/// makes createTexture fail.
		static constexpr std::uint32_t kMaxDepthTargets = 64;
		/// The same for the textures of TextureUsage::RenderTarget. The images of a swap chain do not
		/// count: it has its own heap.
		static constexpr std::uint32_t kMaxRenderTargets = 64;

		/// Creates and initializes the device: debug layer, adapter, device, queues,
		/// descriptor heaps. nullptr if one of these steps fails; the reason is in the log.
		[[nodiscard]] static std::unique_ptr<Device> create();
		/// Waits for the GPU to finish its work, then releases everything.
		~Device() override;

		/// Always rhi::Backend::D3D12.
		[[nodiscard]] rhi::Backend backend() const noexcept override;
		/// The name of the adapter, from its DXGI description.
		[[nodiscard]] std::string_view adapterName() const noexcept override;
		/// A flip-model swap chain on the window, presented by the direct queue. nullptr on failure.
		[[nodiscard]] std::unique_ptr<rhi::SwapChain> createSwapChain(platform::Window& window) override;
		/// Sends the copies that wait, marks the end of a frame on both queues and waits until the GPU reaches it.
		void waitIdle() override;

		// The textures of the backend, found by their handle. Not part of rhi::Device: only the
		// D3D12 swap chain and command list use them.

		/// Keeps texture in the pool and returns its handle.
		rhi::TextureHandle addTexture(Texture texture);
		/// Removes the texture of handle from the pool, which releases its resource, and frees its
		/// view if it has one. The GPU must no longer use it.
		void removeTexture(rhi::TextureHandle handle);
		/// The texture of handle, or nullptr if the handle is null or stale.
		[[nodiscard]] Texture* texture(rhi::TextureHandle handle);

		/// The D3D12 device itself, for the swap chain and the command list to create their objects.
		[[nodiscard]] ID3D12Device& nativeDevice() const noexcept;

		/// A d3d12::CommandList with one allocator per frame in flight.
		[[nodiscard]] std::unique_ptr<rhi::CommandList> createCommandList(rhi::QueueType queue) override;
		using rhi::Device::createCommandList;
		/// Waits for the fence value noted at the end of the last frame of this slot, on both queues.
		void beginFrame() override;
		/// Sends the copies that wait, then executes list on its queue, and notes when its readbacks will be
		/// done. The copies are always for the graphics queue: the other one waits for them. list must be a
		/// d3d12::CommandList. A point of after that no submit() gave is logged and ignored.
		rhi::SyncPoint submit(rhi::CommandList& list, std::initializer_list<rhi::SyncPoint> after) override;
		using rhi::Device::submit;
		/// Sends the copies that wait, marks the end of the frame on both queues, notes the value for this
		/// slot, moves to the next slot.
		void endFrame() override;

		/// One of the two queues.
		[[nodiscard]] Queue& queue(rhi::QueueType type) noexcept;

		/// The slot of the current frame, from 0 to rhi::kFramesInFlight - 1. The command list
		/// records into the allocator of this slot.
		[[nodiscard]] std::uint32_t frameIndex() const noexcept;

		/// The upload memory of the current frame's constants, for CommandList::setConstants
		/// (ADR-0018, section 2). endFrame() retires its pages, beginFrame() and waitIdle() take
		/// back the ones the GPU is done with.
		[[nodiscard]] ConstantAllocator& constants() noexcept;

		/// The descriptor heaps, for the command list to build the tables of a draw (ADR-0020,
		/// section 7). beginFrame() starts the texture tables of the frame again.
		[[nodiscard]] DescriptorHeaps& descriptors() noexcept;

		/// How the GPU reads the numbers of an indirect dispatch, and of an indirect draw, for
		/// CommandList (ADR-0022, section 6).
		[[nodiscard]] ID3D12CommandSignature& dispatchSignature() const noexcept;
		[[nodiscard]] ID3D12CommandSignature& drawIndexedSignature() const noexcept;

		/// The fence value that the next endFrame() or waitIdle() signals.
		[[nodiscard]] std::uint64_t currentFrame() const override { return _fenceValue + 1; }
		/// The last fence value both queues have reached: what this frame used can be released.
		[[nodiscard]] std::uint64_t completedFrame() const override;

		/// A buffer in video memory. The copy of desc.initialData is recorded by the uploader, and
		/// sent before the next work of the GPU: the buffer can be drawn at once (ADR-0020, section
		/// 1). A null handle on failure.
		[[nodiscard]] rhi::BufferHandle createBuffer(const rhi::BufferDesc& desc) override;
		/// Recorded by the uploader, as the first data of a buffer.
		[[nodiscard]] bool writeBuffer(rhi::BufferHandle buffer, std::uint64_t offset, const void* data, std::uint64_t size) override;
		/// Releases the buffer once the GPU is done with the frames that may use it.
		void destroy(rhi::BufferHandle buffer) override;
		/// The buffer of handle, or nullptr if the handle is null or stale.
		[[nodiscard]] Buffer* buffer(rhi::BufferHandle handle);

		/// A pipeline state and its root signature, of the tiers its shaders' constant buffers,
		/// textures and samplers need, from the device's cache (ADR-0018, section 3; ADR-0020,
		/// section 7). A null handle on failure, among them two
		/// shaders reading the same slot with different sizes.
		[[nodiscard]] rhi::PipelineHandle createPipeline(const rhi::PipelineDesc& desc) override;
		/// Releases the pipeline once the GPU is done with the frames that may use it.
		void destroy(rhi::PipelineHandle pipeline) override;
		/// The pipeline of handle, or nullptr if the handle is null or stale.
		[[nodiscard]] Pipeline* pipeline(rhi::PipelineHandle handle);

		/// A compute pipeline state, with a root signature from the same cache as the others.
		[[nodiscard]] rhi::ComputePipelineHandle createComputePipeline(const rhi::ComputePipelineDesc& desc) override;
		/// Releases the compute pipeline once the GPU is done with the frames that may use it.
		void destroy(rhi::ComputePipelineHandle pipeline) override;
		/// The compute pipeline of handle, or nullptr if the handle is null or stale.
		[[nodiscard]] ComputePipeline* computePipeline(rhi::ComputePipelineHandle handle);

		/// A texture in video memory. A depth target gets two views, to draw with it (ADR-0019, section
		/// 2) and to read it (ADR-0022, section 3), and is created in the DepthWrite state. The levels of a sampled texture are
		/// copied by the uploader, like the data of a buffer (ADR-0020, section 2). A render target gets
		/// two views, to draw into it and to read it, and is created in the RenderTarget state
		/// (ADR-0021, section 9). A storage texture gets one view to read it and one per level to write
		/// it, and is created in the ShaderRead state (ADR-0022, section 3).
		/// A null handle on failure, among them no view left in a heap.
		[[nodiscard]] rhi::TextureHandle createTexture(const rhi::TextureDesc& desc) override;
		/// Releases the texture and its view once the GPU is done with the frames that may use them.
		/// Refuses an image of the swap chain, which is not its own.
		void destroy(rhi::TextureHandle texture) override;

		/// Translates desc for D3D12, unless a sampler of the same description exists already.
		[[nodiscard]] rhi::SamplerHandle createSampler(const rhi::SamplerDesc& desc) override;
		[[nodiscard]] const rhi::SamplerDesc* samplerDesc(rhi::SamplerHandle handle) const override;
		/// The sampler of handle, or nullptr if the handle is null.
		[[nodiscard]] Sampler* sampler(rhi::SamplerHandle handle);

		/// Where the storage buffers are, for the command lists. Empty unless rhi::kChecksStates.
		[[nodiscard]] const rhi::BufferStates& bufferStates() const noexcept { return _bufferStates; }

		/// Keeps readback in the pool and returns its handle. For the command list, which records its
		/// copy; not part of rhi::Device.
		rhi::ReadbackHandle addReadback(Readback readback);
		/// Copies the pixels out of the readback heap without the padding D3D12 puts between rows.
		[[nodiscard]] std::optional<rhi::ReadbackData> takeReadback(rhi::ReadbackHandle readback) override;
		/// Releases the buffer once the GPU is done with the copy.
		void destroy(rhi::ReadbackHandle readback) override;
	private:
		// A destroyed resource the GPU may still read: released once the fence reaches fenceValue
		// (ADR-0016, section 3). One kind per Tag: Pending<rhi::BufferTag>, for example.
		template<typename Tag>
		struct Pending {
			rhi::Handle<Tag> handle;
			std::uint64_t fenceValue;	// the next signal after destroy(): it follows all the work that may use the resource
		};

		Device() = default;

		// The steps of create(), in this order. Each one returns false on failure.
		bool enableDebugLayer();	// debug builds only; must come before createDevice()
		bool pickAdapter();			// fills _factory, _adapter and _adapterName
		bool createDevice();
		bool createQueue();			// the direct (graphics) queue and its fences
		bool createTargetHeaps();	// the heaps of the render target and depth views, all of them free
		bool createCommandSignatures();	// of the indirect draws and dispatches
		// A heap of createTargetHeaps(): count views of a type, whose addresses go to free.
		bool createTargetHeap(D3D12_DESCRIPTOR_HEAP_TYPE type, std::uint32_t count, Microsoft::WRL::ComPtr<ID3D12DescriptorHeap>& heap, std::vector<D3D12_CPU_DESCRIPTOR_HANDLE>& free);

		// Releases the pending buffers, pipelines and textures whose fence value the GPU has reached. After a
		// wait on the fence: beginFrame() and waitIdle().
		void releaseCompleted();
		// The work of releaseCompleted() for one list and its pool. Defined in Device.cpp, the only
		// file that calls it.
		template<typename Tag, typename T>
		static void releaseCompleted(std::vector<Pending<Tag>>& pending, rhi::Pool<Tag, T>& pool, std::uint64_t completed);

		// How many slots of each kind a root signature has, each number rounded up by slotTier().
		struct RootSignatureKey {
			std::uint32_t constants;
			std::uint32_t textures;
			std::uint32_t samplers;
			std::uint32_t storage;
			bool isCompute;		// compute pipelines have their own (ADR-0022, section 4)
			auto operator<=>(const RootSignatureKey&) const = default;
		};
		// The tier for slotsUsed slots of one kind (highest slot + 1): rounded up to 0, 1, 2, 4, 8 or 16.
		static std::uint32_t slotTier(std::uint32_t slotsUsed) noexcept;
		// The root signature of these tiers, from the cache, created the first time. Null on failure,
		// after logging why.
		ID3D12RootSignature* rootSignature(const RootSignatureKey& key);

		// Fills bindings, its root signature included, from what the shaders of a pipeline use: a vertex
		// and a pixel shader, or a compute shader. False, after an error in the log, for a slot past the last
		// one, a slot two shaders read differently, or a u register outside a compute shader.
		bool createBindings(std::span<const rhi::ShaderBytecode* const> shaders, std::string_view name, PipelineBindings& bindings);

		// The usages of createTexture(), which has checked the size.
		rhi::TextureHandle createDepthTarget(const rhi::TextureDesc& desc);
		rhi::TextureHandle createSampledTexture(const rhi::TextureDesc& desc);
		rhi::TextureHandle createRenderTarget(const rhi::TextureDesc& desc);
		rhi::TextureHandle createStorageTexture(const rhi::TextureDesc& desc);
		// Frees the views of a texture for shaders, to read it and to write it, if it has some.
		void removeShaderViews(const Texture& texture);

		// Removes a buffer from the pool, which releases its resource, and frees its views if it has some.
		void removeBuffer(rhi::BufferHandle handle);

		// Sends the copies recorded by the uploader, if any. Before each submit(), so that the draws
		// find their data, and before each signal: a resource destroyed since then is released once
		// the fence reaches it, and its copy must not come later.
		void flushUploads();

		// Blocks until both queues have finished the frame value: at once if the GPU is already there.
		void waitForFence(std::uint64_t value);
		// Marks the end of the next frame, _fenceValue + 1, on both queues. False if one of them failed: the
		// frame would never end.
		bool signalFrame();

		// Declared in creation order: members are destroyed in reverse, so the fence and the
		// queue go before the device that created them.
		Microsoft::WRL::ComPtr<IDXGIFactory6> _factory;
		Microsoft::WRL::ComPtr<IDXGIAdapter1> _adapter;
		Microsoft::WRL::ComPtr<ID3D12Device> _device;
		Queue _graphics;
		Queue _compute;
		std::uint64_t _lastUpload{ 0 };		// the last list of the uploader, on _graphics; 0: none
		// The last value given to Queue::endFrame(). Not the number of a list, which Queue::execute()
		// gives: what is destroyed now waits for _fenceValue + 1, after all the lists of the frame.
		std::uint64_t _fenceValue{ 0 };
		std::string _adapterName;
		// The fence value signalled at the end of the last frame that used each slot; 0: nothing
		// to wait for.
		std::array<std::uint64_t, rhi::kFramesInFlight> _frameFenceValues{};
		std::uint32_t _frameIndex{ 0 };		// the slot of the current frame

		// Destroyed, not yet released.
		std::vector<Pending<rhi::BufferTag>> _pendingBuffers;
		std::vector<Pending<rhi::PipelineTag>> _pendingPipelines;
		std::vector<Pending<rhi::ComputePipelineTag>> _pendingComputePipelines;
		std::vector<Pending<rhi::TextureTag>> _pendingTextures;
		std::vector<Pending<rhi::ReadbackTag>> _pendingReadbacks;

		Microsoft::WRL::ComPtr<ID3D12CommandSignature> _dispatchSignature;
		Microsoft::WRL::ComPtr<ID3D12CommandSignature> _drawIndexedSignature;

		// The views of the depth targets: kMaxDepthTargets places, and the ones no texture uses.
		// createTexture() takes one, removeTexture() gives it back.
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> _dsvHeap;
		std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> _freeDsvs;
		// The same for the render targets.
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> _rtvHeap;
		std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> _freeRtvs;

		// Last: destroyed first, so their resources go before the device that created them.
		// Empty until createDevice(): the allocator needs the device to create its pages.
		std::optional<ConstantAllocator> _constants;
		std::optional<Uploader> _uploader;
		std::unique_ptr<DescriptorHeaps> _descriptors;	// set by create(), last step
		std::map<RootSignatureKey, Microsoft::WRL::ComPtr<ID3D12RootSignature>> _rootSignatures;
		rhi::Pool<rhi::TextureTag, Texture> _textures;
		rhi::Pool<rhi::BufferTag, Buffer> _buffers;
		rhi::BufferStates _bufferStates;	// of the storage buffers; Debug builds only
		rhi::Pool<rhi::PipelineTag, Pipeline> _pipelines;
		rhi::Pool<rhi::ComputePipelineTag, ComputePipeline> _computePipelines;
		rhi::Pool<rhi::ReadbackTag, Readback> _readbacks;
		rhi::Pool<rhi::SamplerTag, Sampler> _samplers;
		std::vector<rhi::SamplerHandle> _samplerHandles;	// all of them, for createSampler() to search
	};
}
