#pragma once

/// @file
/// The Direct3D 12 command list, private to the D3D12 backend (ADR-0016, step 3).

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "D3D12/Pipeline.h"
#include "RHI/BufferStates.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/ShaderFile.h"

namespace lattice::d3d12 {
	class Device;
	struct Buffer;

	/// The command list of the D3D12 backend: a direct (graphics) or compute command list and one command
	/// allocator per frame in flight. Its textures are found in the device's pool, so the device
	/// must outlive it.
	class CommandList final : public rhi::CommandList
	{
	public:
		/// Creates the allocators and the list, closed: begin() can always start with a reset.
		/// nullptr on failure; the reason is in the log.
		[[nodiscard]] static std::unique_ptr<CommandList> create(Device& device, rhi::QueueType queue);
		void begin() override;
		void end() override;
		/// A transition, or a UAV barrier from ShaderWrite to ShaderWrite: the state does not change then.
		void barrier(rhi::TextureHandle texture, rhi::ResourceState before, rhi::ResourceState after) override;
		/// The same for a buffer. D3D12 puts buffers back in COMMON after each submission, which the RHI does not
		/// know: the first barrier of a list starts from there, whatever before is (ADR-0027, section 1).
		void barrier(rhi::BufferHandle buffer, rhi::ResourceState before, rhi::ResourceState after) override;
		void clearRenderTarget(rhi::TextureHandle target, const math::Vec4& color) override;
		/// Clears to 0, the farthest depth with reversed-Z: the value createTexture announced, which
		/// makes the clear fast.
		void clearDepth(rhi::TextureHandle texture) override;
		/// Refuses both targets, and keeps the ones already set, if either is not valid. A null depth
		/// is valid: no depth target.
		void setRenderTarget(rhi::TextureHandle target, rhi::TextureHandle depth) override;
		void setViewport(const rhi::Viewport& viewport) override;
		void setScissor(const rhi::Rect& rect) override;
		/// Sets the topology, and the root signature when it is not the one
		/// already set: then every slot set with setConstants is bound again, since a new root
		/// signature forgets its parameters (ADR-0018, section 3). The pipeline state and the
		/// tables are bound by the next draw.
		void setPipeline(rhi::PipelineHandle pipeline) override;
		void setVertexBuffer(rhi::BufferHandle buffer) override;
		/// The stride of the buffer gives the format: 2 bytes for 16-bit indices, 4 for 32-bit ones.
		void setIndexBuffer(rhi::BufferHandle buffer) override;
		/// The second vertex buffer: input slot 1.
		void setInstanceBuffer(rhi::BufferHandle buffer) override;
		/// Copies the constants into the device's ConstantAllocator, and binds them as root CBV
		/// slot when the current root signature has it; otherwise the next setPipeline does.
		void setConstants(std::uint32_t slot, const void* data, std::uint32_t size) override;
		// The template setConstants(slot, value) of rhi::CommandList: hidden by the override above
		// without this.
		using rhi::CommandList::setConstants;
		/// Only notes the texture: the next draw or dispatch builds the table of all those its shaders read.
		void setTexture(std::uint32_t slot, rhi::TextureHandle texture) override;
		/// Only notes the buffer, as setTexture does.
		void setBuffer(std::uint32_t slot, rhi::BufferHandle buffer) override;
		/// Only notes the buffer, as setTexture does: the next dispatch builds the table.
		void setStorageBuffer(std::uint32_t slot, rhi::BufferHandle buffer) override;
		/// Only notes the sampler, as setTexture does.
		void setSampler(std::uint32_t slot, rhi::SamplerHandle sampler) override;
		/// Only notes the texture and its level, as setTexture does: the next dispatch builds the table.
		void setStorageTexture(std::uint32_t slot, rhi::TextureHandle texture, std::uint32_t level) override;
		/// Sets the pipeline state, and the compute root signature as setPipeline does the graphics one.
		void setComputePipeline(rhi::ComputePipelineHandle pipeline) override;
		/// Runs only if a compute pipeline is set, and every slot its shader uses, as for a draw.
		void dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) override;
		/// Same checks as dispatch(), but for the numbers of groups, and the arguments must be inside the
		/// buffer.
		void dispatchIndirect(rhi::BufferHandle arguments, std::uint32_t offset) override;
		/// Draws only if a pipeline is set, its depthFormat matches the depth target set (or there is
		/// none on either side), firstVertex is 0 if the pipeline reads no vertex buffer, every constant slot its shaders read was set with at least the size
		/// they read, and every texture, buffer and sampler slot too; otherwise logs why and draws nothing. No default for firstVertex
		/// here: the one of rhi::CommandList applies.
		void draw(std::uint32_t vertexCount, std::uint32_t firstVertex) override;
		/// Same checks as draw(), and the indices asked for must be inside the index buffer set;
		/// otherwise logs why and draws nothing.
		void drawIndexed(std::uint32_t indexCount, std::uint32_t firstIndex, std::int32_t baseVertex, std::uint32_t instanceCount, std::uint32_t firstInstance) override;
		/// Same checks as drawIndexed(), but for the numbers of the draws, and the arguments and the count
		/// must be inside their buffers.
		void drawIndexedIndirect(rhi::BufferHandle arguments, std::uint32_t offset, std::uint32_t maxDraws, rhi::BufferHandle count, std::uint32_t countOffset) override;

		/// Creates the buffer of the copy in a readback heap, and records the copy into it.
		[[nodiscard]] rhi::ReadbackHandle readTexture(rhi::TextureHandle texture, std::uint32_t level) override;
		/// Copies data into the upload memory of the frame, and records the copy from there to the buffer.
		void updateBuffer(rhi::BufferHandle buffer, std::uint32_t offset, const void* data, std::uint32_t size) override;
		/// Creates the buffer of the copy in a readback heap, as readTexture does.
		[[nodiscard]] rhi::ReadbackHandle readBuffer(rhi::BufferHandle buffer, std::uint32_t offset, std::uint32_t size) override;
		/// The copies recorded since begin(): the device notes when they will be done, in submit().
		[[nodiscard]] const std::vector<rhi::ReadbackHandle>& readbacks() const noexcept;

		/// What the commands recorded since begin() expect of the storage buffers: the device checks it, in
		/// submit(). Empty unless rhi::kChecksStates.
		[[nodiscard]] const rhi::ListBufferStates& bufferStates() const noexcept;

		/// The queue it was created for.
		[[nodiscard]] rhi::QueueType queue() const noexcept;
		/// The D3D12 list itself, for the device to submit it.
		[[nodiscard]] ID3D12GraphicsCommandList& native() const noexcept;
	private:
		CommandList() = default;

		// False, after an error in the log, on the compute queue, which cannot draw. call is the method that
		// asks.
		bool isGraphics(const char* call) const;
		// The same for the states of a barrier (ADR-0027, section 2).
		bool canUseStates(rhi::ResourceState before, rhi::ResourceState after) const;

		// The checks common to updateBuffer(), readBuffer() and the indirect commands: a storage buffer, and
		// a part that is inside it. verb starts the error: "Update", "Read". nullptr after an error in the log.
		const Buffer* storageBuffer(rhi::BufferHandle handle, std::uint32_t offset, std::uint64_t size, const char* verb) const;

		// The pipeline of the draws, or the one of the dispatches, and what is bound for it: D3D12 keeps
		// two sets of root parameters, each with its functions (ADR-0022, section 4).
		struct Stage {
			bool isCompute{false};
			bool hasPipeline{false};
			// Of the current pipeline. A copy: a pointer into the device's pool is invalid after the next
			// createPipeline.
			PipelineBindings bindings;
			// Since the table bound on _list: the next draw or dispatch binds another.
			bool texturesChanged{true};
			bool samplersChanged{true};
			bool storageChanged{true};
		};

		// The work common to setPipeline() and setComputePipeline(): the root signature, and the
		// constants it needs again if it is not the one already set.
		void setBindings(Stage& stage, const PipelineBindings& bindings);
		// The checks common to draws and dispatches: every slot the pipeline of stage uses is set, with
		// a resource that still exists and has the right size. Logs why when it returns false.
		bool canUse(const Stage& stage) const;
		// The same for the arguments of an indirect command, whose offset is also a multiple of 4.
		const Buffer* argumentBuffer(rhi::BufferHandle handle, std::uint32_t offset, std::uint64_t size, const char* verb) const;
		// canUse() for a dispatch, and that a compute pipeline is set.
		bool canDispatch() const;
		// The instance buffer is set, if the pipeline reads one, and has these instances. After canDraw().
		// Logs why when it returns false.
		bool hasInstances(std::uint32_t instanceCount, std::uint32_t firstInstance) const;
		// The checks common to the draws: a pipeline, targets that match it, and
		// canUse(). Logs why when it returns false.
		bool canDraw() const;
		// Binds the tables the pipeline of stage reads, if they changed since the last time. After
		// canUse(). False, after an error in the log, if a descriptor heap is full.
		bool bindTables(Stage& stage);
		// The graphics or the compute function of D3D12.
		void setRootConstants(const Stage& stage, std::uint32_t slot, D3D12_GPU_VIRTUAL_ADDRESS gpu);
		// The work of both barrier(), for a resource that exists. Nothing is recorded between two equal
		// states, but for UNORDERED_ACCESS.
		void barrier(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);
		// Notes that this list uses buffer. True the first time since begin(): D3D12 still has it in COMMON.
		bool markUsed(rhi::BufferHandle buffer);
		// Notes that a command needs buffer in one of these states, if it is a storage buffer: the others have
		// no state. Debug builds only.
		void checkState(rhi::BufferHandle buffer, rhi::StateSet accepted);
		// The same for all the buffers the pipeline of stage uses.
		void checkStates(const Stage& stage);
		// Sets state on the list, unless it is the one already set.
		void setState(ID3D12PipelineState* state);
		void setRootTable(const Stage& stage, std::uint32_t parameter, D3D12_GPU_DESCRIPTOR_HANDLE table);

		rhi::QueueType _queue{ rhi::QueueType::Graphics };
		Device* _device{ nullptr };		// finds the textures and the frame slot; outlives the list
		// The memory of the commands, one per frame in flight (Device::frameIndex() picks it): an
		// allocator is reset only once the GPU has run the frame that used it.
		std::array<Microsoft::WRL::ComPtr<ID3D12CommandAllocator>, rhi::kFramesInFlight> _allocators;
		// After the allocators: destroyed before the memory it records into.
		Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> _list;

		// What the list has bound since begin(), which forgets it all.

		// Constants set with setConstants: a GPU address of this frame and the size asked for.
		struct BoundConstants {
			D3D12_GPU_VIRTUAL_ADDRESS gpu{0};	// 0: nothing set
			std::uint32_t size{0};
		};
		std::array<BoundConstants, rhi::kMaxConstantBufferSlots> _constants{};
		// Set with setTexture and setBuffer. They share the t registers: one of the two is null.
		std::array<rhi::TextureHandle, rhi::kMaxTextureSlots> _textures{};
		std::array<rhi::BufferHandle, rhi::kMaxTextureSlots> _buffers{};
		std::array<rhi::SamplerHandle, rhi::kMaxSamplerSlots> _samplers{};	// set with setSampler
		// Set with setStorageBuffer and setStorageTexture. They share the u registers, as above.
		std::array<rhi::BufferHandle, rhi::kMaxStorageSlots> _storageBuffers{};
		struct StorageTexture {
			rhi::TextureHandle texture;
			std::uint32_t level{0};
			bool operator==(const StorageTexture&) const = default;
		};
		std::array<StorageTexture, rhi::kMaxStorageSlots> _storageTextures{};
		Stage _draws;
		Stage _dispatches{ .isCompute = true };
		// D3D12 keeps one pipeline state for both, unlike the RHI: each draw or dispatch sets its own, if
		// the last one was of the other kind.
		Microsoft::WRL::ComPtr<ID3D12PipelineState> _drawState;		// of the current pipeline
		Microsoft::WRL::ComPtr<ID3D12PipelineState> _dispatchState;	// of the current compute pipeline
		ID3D12PipelineState* _state{nullptr};						// the one set on _list
		std::uint32_t _indexCount{0};					// indices in the current index buffer; 0: none set
		rhi::BufferHandle _instanceBuffer;				// null: none set
		std::uint32_t _instanceCount{0};				// elements in the current instance buffer; 0: none set
		std::uint32_t _instanceStride{0};				// bytes of one of them
		bool _pipelineReadsVertices{false};				// Pipeline::readsVertices of the current pipeline
		std::uint32_t _pipelineInstanceStride{0};		// Pipeline::instanceStride of the current pipeline
		rhi::Format _targetFormat{ rhi::Format::Unknown };	// of the current render target; Unknown: none set
		rhi::Format _pipelineTargetFormat{ rhi::Format::Unknown };	// Pipeline::renderTargetFormat of the current pipeline
		rhi::Format _depthFormat{rhi::Format::Unknown};	// of the current depth target; Unknown: none set
		rhi::Format _pipelineDepthFormat{ rhi::Format::Unknown };	// Pipeline::depthFormat of the current pipeline
		std::vector<rhi::ReadbackHandle> _readbacks;	// recorded since begin()
		std::vector<rhi::BufferHandle> _usedBuffers;	// by a command or a barrier since begin(), each one once: see markUsed()
		rhi::ListBufferStates _bufferStates;			// Debug builds only: see checkState()
	};
}
