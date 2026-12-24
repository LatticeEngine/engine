#pragma once

/// @file
/// The Direct3D 12 command list, private to the D3D12 backend (ADR-0016, step 3).

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/ShaderFile.h"

namespace lattice::d3d12 {
	class Device;

	/// The command list of the D3D12 backend: a direct (graphics) command list and one command
	/// allocator per frame in flight. Its textures are found in the device's pool, so the device
	/// must outlive it.
	class CommandList final : public rhi::CommandList
	{
	public:
		/// Creates the allocators and the list, closed: begin() can always start with a reset.
		/// nullptr on failure; the reason is in the log.
		[[nodiscard]] static std::unique_ptr<CommandList> create(Device& device);
		void begin() override;
		void end() override;
		void barrier(rhi::TextureHandle texture, rhi::ResourceState before, rhi::ResourceState after) override;
		void clearRenderTarget(rhi::TextureHandle target, const math::Vec4& color) override;
		/// Clears to 0, the farthest depth with reversed-Z: the value createTexture announced, which
		/// makes the clear fast.
		void clearDepth(rhi::TextureHandle texture) override;
		/// Refuses both targets, and keeps the ones already set, if either is not valid. A null depth
		/// is valid: no depth target.
		void setRenderTarget(rhi::TextureHandle target, rhi::TextureHandle depth) override;
		void setViewport(const rhi::Viewport& viewport) override;
		void setScissor(const rhi::Rect& rect) override;
		/// Sets the pipeline state and the topology, and the root signature when it is not the one
		/// already set: then every slot set with setConstants is bound again, since a new root
		/// signature forgets its parameters (ADR-0018, section 3). The tables of textures and samplers
		/// are bound by the next draw.
		void setPipeline(rhi::PipelineHandle pipeline) override;
		void setVertexBuffer(rhi::BufferHandle buffer) override;
		/// The stride of the buffer gives the format: 2 bytes for 16-bit indices, 4 for 32-bit ones.
		void setIndexBuffer(rhi::BufferHandle buffer) override;
		/// Copies the constants into the device's ConstantAllocator, and binds them as root CBV
		/// slot when the current root signature has it; otherwise the next setPipeline does.
		void setConstants(std::uint32_t slot, const void* data, std::uint32_t size) override;
		// The template setConstants(slot, value) of rhi::CommandList: hidden by the override above
		// without this.
		using rhi::CommandList::setConstants;
		/// Only notes the texture: the next draw builds the table of all those its shaders read.
		void setTexture(std::uint32_t slot, rhi::TextureHandle texture) override;
		/// Only notes the sampler, as setTexture does.
		void setSampler(std::uint32_t slot, rhi::SamplerHandle sampler) override;
		/// Draws only if a pipeline is set, its depthFormat matches the depth target set (or there is
		/// none on either side), every constant slot its shaders read was set with at least the size
		/// they read, and every texture and sampler slot too; otherwise logs why and draws nothing. No default for firstVertex
		/// here: the one of rhi::CommandList applies.
		void draw(std::uint32_t vertexCount, std::uint32_t firstVertex) override;
		/// Same checks as draw(), and the indices asked for must be inside the index buffer set;
		/// otherwise logs why and draws nothing.
		void drawIndexed(std::uint32_t indexCount, std::uint32_t firstIndex, std::int32_t baseVertex) override;

		/// Creates the buffer of the copy in a readback heap, and records the copy into it.
		[[nodiscard]] rhi::ReadbackHandle readTexture(rhi::TextureHandle texture, std::uint32_t level) override;
		/// The copies recorded since begin(): the device notes when they will be done, in submit().
		[[nodiscard]] const std::vector<rhi::ReadbackHandle>& readbacks() const noexcept;

		/// The D3D12 list itself, for the device to submit it.
		[[nodiscard]] ID3D12GraphicsCommandList& native() const noexcept;
	private:
		CommandList() = default;

		// The checks common to draw() and drawIndexed(): a pipeline, targets that match it,
		// and the constants, textures and samplers it reads.
		// Logs why when it returns false.
		bool canDraw() const;
		// Binds the tables of textures and samplers the pipeline reads, if they changed since the last
		// draw. After canDraw(). False, after an error in the log, if a descriptor heap is full.
		bool bindTables();

		Device* _device{ nullptr };		// finds the textures and the frame slot; outlives the list
		// The memory of the commands, one per frame in flight (Device::frameIndex() picks it): an
		// allocator is reset only once the GPU has run the frame that used it.
		std::array<Microsoft::WRL::ComPtr<ID3D12CommandAllocator>, rhi::kFramesInFlight> _allocators;
		// After the allocators: destroyed before the memory it records into.
		Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> _list;

		// What the list has bound since begin(), which forgets it all. No Pipeline*: a pointer
		// into the device's pool is invalid after the next createPipeline. What draw() checks is
		// copied instead.

		// Constants set with setConstants: a GPU address of this frame and the size asked for.
		struct BoundConstants {
			D3D12_GPU_VIRTUAL_ADDRESS gpu{0};	// 0: nothing set
			std::uint32_t size{0};
		};
		std::array<BoundConstants, rhi::kMaxConstantBufferSlots> _constants{};
		ID3D12RootSignature* _rootSignature{nullptr};	// the one set on _list
		bool _hasPipeline{false};
		std::uint32_t _pipelineSlots{0};				// Pipeline::constantSlots of the current pipeline
		std::array<std::uint32_t, rhi::kMaxConstantBufferSlots> _pipelineSizes{};	// its Pipeline::constantSizes
		std::array<rhi::TextureHandle, rhi::kMaxTextureSlots> _textures{};	// set with setTexture
		std::array<rhi::SamplerHandle, rhi::kMaxSamplerSlots> _samplers{};	// set with setSampler
		bool _texturesChanged{true};					// since the table bound on _list: a draw binds another
		bool _samplersChanged{true};
		// Of the current pipeline, as in Pipeline.
		std::uint32_t _textureSlots{0};
		std::uint32_t _samplerSlots{0};
		std::uint32_t _texturesRead{0};
		std::uint32_t _samplersRead{0};
		std::uint32_t _textureParameter{0};
		std::uint32_t _samplerParameter{0};
		std::uint32_t _indexCount{0};					// indices in the current index buffer; 0: none set
		rhi::Format _targetFormat{ rhi::Format::Unknown };	// of the current render target; Unknown: none set
		rhi::Format _pipelineTargetFormat{ rhi::Format::Unknown };	// Pipeline::renderTargetFormat of the current pipeline
		rhi::Format _depthFormat{rhi::Format::Unknown};	// of the current depth target; Unknown: none set
		rhi::Format _pipelineDepthFormat{ rhi::Format::Unknown };	// Pipeline::depthFormat of the current pipeline
		std::vector<rhi::ReadbackHandle> _readbacks;	// recorded since begin()
	};
}
