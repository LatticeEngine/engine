#pragma once

/// @file
/// The Direct3D 12 command list, private to the D3D12 backend (ADR-0016, step 3).

#include <array>
#include <cstdint>
#include <memory>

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
		void setRenderTarget(rhi::TextureHandle target) override;
		void setViewport(const rhi::Viewport& viewport) override;
		void setScissor(const rhi::Rect& rect) override;
		/// Sets the pipeline state and the topology, and the root signature when it is not the one
		/// already set: then every slot set with setConstants is bound again, since a new root
		/// signature forgets its parameters (ADR-0018, section 3).
		void setPipeline(rhi::PipelineHandle pipeline) override;
		void setVertexBuffer(rhi::BufferHandle buffer) override;
		/// Copies the constants into the device's ConstantAllocator, and binds them as root CBV
		/// slot when the current root signature has it; otherwise the next setPipeline does.
		void setConstants(std::uint32_t slot, const void* data, std::uint32_t size) override;
		// The template setConstants(slot, value) of rhi::CommandList: hidden by the override above
		// without this.
		using rhi::CommandList::setConstants;
		/// Draws only if a pipeline is set and every slot its shaders read was set with at least
		/// the size they read; otherwise logs why and draws nothing. No default for firstVertex
		/// here: the one of rhi::CommandList applies.
		void draw(std::uint32_t vertexCount, std::uint32_t firstVertex) override;

		/// The D3D12 list itself, for the device to submit it.
		[[nodiscard]] ID3D12GraphicsCommandList& native() const noexcept;
	private:
		CommandList() = default;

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
	};
}
