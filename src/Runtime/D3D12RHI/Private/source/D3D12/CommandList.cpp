#include "D3D12/CommandList.h"

#include "D3D12/Buffer.h"
#include "D3D12/Device.h"
#include "D3D12/Pipeline.h"
#include "D3D12/Texture.h"
#include "Logging/Logger.h"

namespace lattice::d3d12 {
	namespace {
		// The D3D12 state of an RHI state.
		D3D12_RESOURCE_STATES toD3D12(rhi::ResourceState state)
		{
			switch (state)
			{
			case rhi::ResourceState::Present:		return D3D12_RESOURCE_STATE_PRESENT;
			case rhi::ResourceState::RenderTarget:	return D3D12_RESOURCE_STATE_RENDER_TARGET;
			case rhi::ResourceState::Common:		return D3D12_RESOURCE_STATE_COMMON;
			}
			return D3D12_RESOURCE_STATE_COMMON;
		}
	}

	std::unique_ptr<CommandList> CommandList::create(Device& device)
	{
		std::unique_ptr<CommandList> list(new CommandList());
		list->_device = &device;

		for (Microsoft::WRL::ComPtr<ID3D12CommandAllocator>& allocator : list->_allocators)
		{
			const HRESULT hr = device.nativeDevice().CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator));
			if (FAILED(hr))
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create a command allocator (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
				return nullptr;
			}
		}

		// Mask 0: the only GPU. No pipeline state: there is nothing to draw yet, only clears.
		const HRESULT hr = device.nativeDevice().CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, list->_allocators[0].Get(), nullptr, IID_PPV_ARGS(&list->_list));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the command list (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return nullptr;
		}

		// A new list is open: closed now, so that begin() can always start with a reset.
		list->_list->Close();
		return list;
	}

	void CommandList::begin()
	{
		// The allocator of this frame slot: the other one may still be read by the GPU.
		const std::uint32_t frame = _device->frameIndex();

		// Forgets the commands stored in the allocator: the GPU must have run them.
		// Device::beginFrame() waited for the fence of this slot (ADR-0016, section 3).
		HRESULT hr = _allocators[frame]->Reset();
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not reset command allocator {} (HRESULT 0x{:08X})", frame, static_cast<unsigned long>(hr));
			return;
		}

		// Opens the list again, recording into that allocator.
		hr = _list->Reset(_allocators[frame].Get(), nullptr);
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not reset the command list (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
		}
	}

	void CommandList::end()
	{
		const HRESULT hr = _list->Close();
		if (FAILED(hr))
		{
			// Most often a wrong command recorded since begin(): the debug layer says which.
			LATTICE_LOG_ERROR(Renderer, "Could not close the command list (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
		}
	}

	void CommandList::barrier(rhi::TextureHandle texture, rhi::ResourceState before, rhi::ResourceState after)
	{
		const Texture* resource = _device->texture(texture);
		if (resource == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Barrier on a null or destroyed texture (slot {}, generation {})", texture.index, texture.generation);
			return;
		}

		D3D12_RESOURCE_BARRIER barrier{};
		barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		barrier.Transition.pResource = resource->resource.Get();
		barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		barrier.Transition.StateBefore = toD3D12(before);
		barrier.Transition.StateAfter = toD3D12(after);
		_list->ResourceBarrier(1, &barrier);
	}

	void CommandList::clearRenderTarget(rhi::TextureHandle target, const math::Vec4& color)
	{
		const Texture* resource = _device->texture(target);
		if (resource == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Clear of a null or destroyed texture (slot {}, generation {})", target.index, target.generation);
			return;
		}
		if (resource->rtv.ptr == 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Clear of a texture that is not a render target (slot {})", target.index);
			return;
		}

		// D3D12 wants four floats in a row: red, green, blue, alpha. 0 rectangles: the whole image.
		const float rgba[4] = { color.x, color.y, color.z, color.w };
		_list->ClearRenderTargetView(resource->rtv, rgba, 0, nullptr);
	}

	void CommandList::setRenderTarget(rhi::TextureHandle target)
	{
		const Texture* resource = _device->texture(target);
		if (resource == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Render target is a null or destroyed texture (slot {}, generation {})", target.index, target.generation);
			return;
		}
		if (resource->rtv.ptr == 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Render target is a texture that is not a render target (slot {})", target.index);
			return;
		}

		// One target, no depth buffer.
		_list->OMSetRenderTargets(1, &resource->rtv, FALSE, nullptr);
	}

	void CommandList::setViewport(const rhi::Viewport& viewport)
	{
		D3D12_VIEWPORT d3dViewport{};
		d3dViewport.TopLeftX = viewport.x;
		d3dViewport.TopLeftY = viewport.y;
		d3dViewport.Width = viewport.width;
		d3dViewport.Height = viewport.height;
		d3dViewport.MinDepth = viewport.minDepth;
		d3dViewport.MaxDepth = viewport.maxDepth;
		_list->RSSetViewports(1, &d3dViewport);
	}

	void CommandList::setScissor(const rhi::Rect& rect)
	{
		// D3D12 describes a rectangle by its edges, not its size.
		D3D12_RECT d3dRect{};
		d3dRect.left = static_cast<LONG>(rect.x);
		d3dRect.top = static_cast<LONG>(rect.y);
		d3dRect.right = static_cast<LONG>(rect.x + static_cast<std::int64_t>(rect.width));
		d3dRect.bottom = static_cast<LONG>(rect.y + static_cast<std::int64_t>(rect.height));
		_list->RSSetScissorRects(1, &d3dRect);
	}

	void CommandList::setPipeline(rhi::PipelineHandle handle)
	{
		const Pipeline* pipeline = _device->pipeline(handle);
		if (pipeline == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a null or destroyed pipeline (slot {}, generation {})", handle.index, handle.generation);
			return;
		}

		// The root signature is set apart from the pipeline state that contains it: the resources
		// bound to the list stay bound across pipelines that share it.
		_list->SetGraphicsRootSignature(pipeline->rootSignature.Get());
		_list->SetPipelineState(pipeline->pipelineState.Get());
		_list->IASetPrimitiveTopology(pipeline->topology);
	}

	void CommandList::setVertexBuffer(rhi::BufferHandle handle)
	{
		const Buffer* buffer = _device->buffer(handle);
		if (buffer == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a null or destroyed vertex buffer (slot {}, generation {})", handle.index, handle.generation);
			return;
		}

		// A view: where the vertices are on the GPU, how many bytes, how far apart.
		D3D12_VERTEX_BUFFER_VIEW view{};
		view.BufferLocation = buffer->resource->GetGPUVirtualAddress();
		view.SizeInBytes = buffer->size;
		view.StrideInBytes = buffer->stride;
		_list->IASetVertexBuffers(0, 1, &view);	// slot 0: the InputSlot of the input layout
	}

	void CommandList::draw(std::uint32_t vertexCount, std::uint32_t firstVertex)
	{
		// One instance: the vertices are drawn once.
		_list->DrawInstanced(vertexCount, 1, firstVertex, 0);
	}

	ID3D12GraphicsCommandList& CommandList::native() const noexcept
	{
		return *_list.Get();
	}
}
