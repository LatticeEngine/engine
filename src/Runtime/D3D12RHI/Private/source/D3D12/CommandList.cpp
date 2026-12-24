#include "D3D12/CommandList.h"

#include <cstring>
#include <optional>

#include "D3D12/Buffer.h"
#include "D3D12/ConstantAllocator.h"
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
			case rhi::ResourceState::DepthWrite:	return D3D12_RESOURCE_STATE_DEPTH_WRITE;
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

		// A reset list has nothing bound, and the last frame's constants are in pages the
		// allocator may already give to this frame.
		_constants = {};
		_rootSignature = nullptr;
		_hasPipeline = false;
		_pipelineSlots = 0;
		_pipelineSizes = {};
		_indexCount = 0;
		_depthFormat = rhi::Format::Unknown;
		_pipelineDepthFormat = rhi::Format::Unknown;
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

	void CommandList::clearDepth(rhi::TextureHandle texture)
	{
		const Texture* resource = _device->texture(texture);
		if (resource == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Depth clear of a null or destroyed texture (slot {}, generation {})", texture.index, texture.generation);
			return;
		}
		if (resource->dsv.ptr == 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Depth clear of a texture that is not a depth target (slot {})", texture.index);
			return;
		}

		// 0: the farthest depth with reversed-Z. 0 rectangles: the whole texture.
		_list->ClearDepthStencilView(resource->dsv, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, nullptr);
	}

	void CommandList::setRenderTarget(rhi::TextureHandle target, rhi::TextureHandle depth)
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

		// A null handle means no depth target; any other must be one.
		const Texture* depthResource = nullptr;
		if (!depth.isNull())
		{
			depthResource = _device->texture(depth);
			if (depthResource == nullptr || depthResource->dsv.ptr == 0)
			{
				LATTICE_LOG_ERROR(Renderer, "Depth target is a destroyed texture or not a depth target (slot {}, generation {})", depth.index, depth.generation);
				return;
			}
		}

		_list->OMSetRenderTargets(1, &resource->rtv, FALSE, depthResource ? &depthResource->dsv : nullptr);
		_depthFormat = depthResource ? depthResource->format : rhi::Format::Unknown;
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

		// The root signature is set apart from the pipeline state: the constants bound to the list
		// stay bound across pipelines that share it. Another one forgets them: bind them again.
		if (pipeline->rootSignature.Get() != _rootSignature)
		{
			_rootSignature = pipeline->rootSignature.Get();
			_list->SetGraphicsRootSignature(_rootSignature);
			for (std::uint32_t slot = 0; slot < pipeline->constantSlots; ++slot)
			{
				if (_constants[slot].gpu != 0)
					_list->SetGraphicsRootConstantBufferView(slot, _constants[slot].gpu);
			}
		}

		_hasPipeline = true;
		_pipelineSlots = pipeline->constantSlots;
		_pipelineSizes = pipeline->constantSizes;
		_pipelineDepthFormat = pipeline->depthFormat;
		_list->SetPipelineState(pipeline->pipelineState.Get());
		_list->IASetPrimitiveTopology(pipeline->topology);
	}

	void CommandList::setConstants(std::uint32_t slot, const void* data, std::uint32_t size)
	{
		if (slot >= rhi::kMaxConstantBufferSlots)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of constants at slot b{}: the last slot is b{}", slot, rhi::kMaxConstantBufferSlots - 1);
			return;
		}
		if (data == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of constants at slot b{} from a null pointer", slot);
			return;
		}

		// The allocator logs why when it refuses (0 bytes, more than 64 KiB).
		const std::optional<ConstantAllocator::Allocation> allocation = _device->constants().allocate(size);
		if (!allocation)
			return;

		std::memcpy(allocation->cpu, data, size);
		_constants[slot] = { allocation->gpu, size };

		// Bound now if the root signature set has this slot; else by the next setPipeline.
		if (slot < _pipelineSlots)
			_list->SetGraphicsRootConstantBufferView(slot, allocation->gpu);
	}

	void CommandList::setVertexBuffer(rhi::BufferHandle handle)
	{
		const Buffer* buffer = _device->buffer(handle);
		if (buffer == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a null or destroyed vertex buffer (slot {}, generation {})", handle.index, handle.generation);
			return;
		}

		if (buffer->usage != rhi::BufferUsage::Vertex)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a buffer that is not a vertex buffer (slot {})", handle.index);
			return;
		}

		// A view: where the vertices are on the GPU, how many bytes, how far apart.
		D3D12_VERTEX_BUFFER_VIEW view{};
		view.BufferLocation = buffer->resource->GetGPUVirtualAddress();
		view.SizeInBytes = buffer->size;
		view.StrideInBytes = buffer->stride;
		_list->IASetVertexBuffers(0, 1, &view);	// slot 0: the InputSlot of the input layout
	}

	void CommandList::setIndexBuffer(rhi::BufferHandle handle)
	{
		const Buffer* buffer = _device->buffer(handle);
		if (buffer == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a null or destroyed index buffer (slot {}, generation {})", handle.index, handle.generation);
			return;
		}

		if (buffer->usage != rhi::BufferUsage::Index)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a buffer that is not an index buffer (slot {})", handle.index);
			return;
		}

		// A view: like the vertex one, with a format in place of the stride. createBuffer accepts only
		// indices of 2 or 4 bytes.
		D3D12_INDEX_BUFFER_VIEW view{};
		view.BufferLocation = buffer->resource->GetGPUVirtualAddress();
		view.SizeInBytes = buffer->size;
		view.Format = buffer->stride == 2 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT;
		_list->IASetIndexBuffer(&view);
		_indexCount = buffer->size / buffer->stride;
	}

	bool CommandList::canDraw() const
	{
		if (!_hasPipeline)
		{
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: no pipeline is set");
			return false;
		}

		// Undefined in D3D12, and only the debug layer would say it.
		if (_pipelineDepthFormat != _depthFormat)
		{
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: {}", _depthFormat == rhi::Format::Unknown
				? "the pipeline has a depthFormat, and no depth target is set"
				: "a depth target is set, and the pipeline has another depthFormat");
			return false;
		}

		// An unset root CBV makes the GPU read an invalid address: check every slot the shaders read.
		for (std::uint32_t slot = 0; slot < rhi::kMaxConstantBufferSlots; ++slot)
		{
			const std::uint32_t needed = _pipelineSizes[slot];
			if (needed == 0)
				continue;
			if (_constants[slot].gpu == 0)
			{
				LATTICE_LOG_ERROR(Renderer, "Draw skipped: the pipeline reads b{}, and no setConstants set it", slot);
				return false;
			}
			if (_constants[slot].size < needed)
			{
				LATTICE_LOG_ERROR(Renderer, "Draw skipped: the pipeline reads {} bytes at b{}, setConstants set only {}", needed, slot, _constants[slot].size);
				return false;
			}
		}

		return true;
	}

	void CommandList::draw(std::uint32_t vertexCount, std::uint32_t firstVertex)
	{
		if (!canDraw())
			return;

		// One instance: the vertices are drawn once.
		_list->DrawInstanced(vertexCount, 1, firstVertex, 0);
	}

	void CommandList::drawIndexed(std::uint32_t indexCount, std::uint32_t firstIndex, std::int32_t baseVertex)
	{
		if (!canDraw())
			return;

		if (_indexCount == 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: no index buffer is set");
			return;
		}

		// In 64 bits: the sum of two large 32-bit numbers would wrap around and pass the check.
		if (static_cast<std::uint64_t>(firstIndex) + indexCount > _indexCount)
		{
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: {} indices from index {}, the index buffer has only {}", indexCount, firstIndex, _indexCount);
			return;
		}

		// One instance; baseVertex is added to every index read.
		_list->DrawIndexedInstanced(indexCount, 1, firstIndex, baseVertex, 0);
	}

	ID3D12GraphicsCommandList& CommandList::native() const noexcept
	{
		return *_list.Get();
	}
}
