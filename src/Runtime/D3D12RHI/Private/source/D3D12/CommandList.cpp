#include "D3D12/CommandList.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>
#include <optional>
#include <span>
#include <utility>

#include "D3D12/Buffer.h"
#include "D3D12/ConstantAllocator.h"
#include "D3D12/DescriptorHeaps.h"
#include "D3D12/Device.h"
#include "D3D12/Pipeline.h"
#include "D3D12/Readback.h"
#include "D3D12/Sampler.h"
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
			case rhi::ResourceState::DepthWrite:	return D3D12_RESOURCE_STATE_DEPTH_WRITE;
			case rhi::ResourceState::CopySource:	return D3D12_RESOURCE_STATE_COPY_SOURCE;
			case rhi::ResourceState::ShaderRead:	return D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
			case rhi::ResourceState::ShaderWrite:	return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
			case rhi::ResourceState::IndirectArgument:	return D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
			case rhi::ResourceState::ComputeRead:	return D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
			case rhi::ResourceState::CopyDest:		return D3D12_RESOURCE_STATE_COPY_DEST;
			}
			return D3D12_RESOURCE_STATE_COMMON;
		}

		// The same for a buffer: the vertex shader can also read it as an instance buffer, which is another
		// state for D3D12, that textures do not have.
		D3D12_RESOURCE_STATES toD3D12Buffer(rhi::ResourceState state)
		{
			const D3D12_RESOURCE_STATES result = toD3D12(state);
			return state == rhi::ResourceState::ShaderRead ? result | D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER : result;
		}

		// What the barriers of a compute list can use: nothing of the draws, nor ShaderRead, which is also
		// for the pixel shaders.
		constexpr rhi::StateSet kComputeStates{ rhi::ResourceState::ComputeRead, rhi::ResourceState::ShaderWrite, rhi::ResourceState::IndirectArgument,
			rhi::ResourceState::CopySource, rhi::ResourceState::CopyDest };

		// A buffer of size bytes the GPU copies into and the CPU reads. Null on failure, after an error
		// in the log.
		Microsoft::WRL::ComPtr<ID3D12Resource> createReadbackBuffer(ID3D12Device& device, std::uint64_t size)
		{
			// Readback heap: the GPU writes it, the CPU reads it.
			D3D12_HEAP_PROPERTIES heap{};
			heap.Type = D3D12_HEAP_TYPE_READBACK;

			D3D12_RESOURCE_DESC desc{};
			desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
			desc.Width = size;
			desc.Height = 1;
			desc.DepthOrArraySize = 1;
			desc.MipLevels = 1;
			desc.Format = DXGI_FORMAT_UNKNOWN;
			desc.SampleDesc.Count = 1;
			desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

			Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
			const HRESULT hr = device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&buffer));
			if (FAILED(hr))
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create a readback buffer of {} bytes (HRESULT 0x{:08X})", size, static_cast<unsigned long>(hr));
				return nullptr;
			}
			return buffer;
		}
	}

	std::unique_ptr<CommandList> CommandList::create(Device& device, rhi::QueueType queue)
	{
		std::unique_ptr<CommandList> list(new CommandList());
		list->_device = &device;
		list->_queue = queue;
		const D3D12_COMMAND_LIST_TYPE type = queue == rhi::QueueType::Compute ? D3D12_COMMAND_LIST_TYPE_COMPUTE : D3D12_COMMAND_LIST_TYPE_DIRECT;

		for (Microsoft::WRL::ComPtr<ID3D12CommandAllocator>& allocator : list->_allocators)
		{
			const HRESULT hr = device.nativeDevice().CreateCommandAllocator(type, IID_PPV_ARGS(&allocator));
			if (FAILED(hr))
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create a command allocator (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
				return nullptr;
			}
		}

		// Mask 0: the only GPU. No pipeline state: there is nothing to draw yet, only clears.
		const HRESULT hr = device.nativeDevice().CreateCommandList(0, type, list->_allocators[0].Get(), nullptr, IID_PPV_ARGS(&list->_list));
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
		_textures = {};
		_buffers = {};
		_samplers = {};
		_storageBuffers = {};
		_storageTextures = {};
		_draws = {};
		_dispatches = { .isCompute = true };
		_drawState.Reset();
		_dispatchState.Reset();
		_state = nullptr;
		_indexCount = 0;
		_instanceBuffer = {};
		_instanceCount = 0;
		_instanceStride = 0;
		_pipelineReadsVertices = false;
		_pipelineInstanceStride = 0;
		_readbacks.clear();
		_usedBuffers.clear();
		if constexpr (rhi::kChecksStates)
			_bufferStates.begin(_device->bufferStates());
		_targetFormat = rhi::Format::Unknown;
		_pipelineTargetFormat = rhi::Format::Unknown;
		_depthFormat = rhi::Format::Unknown;
		_pipelineDepthFormat = rhi::Format::Unknown;

		// The same heaps for the whole list: changing them can be slow.
		_device->descriptors().bind(*_list.Get());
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

		if (!canUseStates(before, after))
			return;

		barrier(resource->resource.Get(), toD3D12(before), toD3D12(after));
	}

	void CommandList::barrier(rhi::BufferHandle handle, rhi::ResourceState before, rhi::ResourceState after)
	{
		const Buffer* buffer = _device->buffer(handle);
		if (buffer == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Barrier on a null or destroyed buffer (slot {}, generation {})", handle.index, handle.generation);
			return;
		}
		if (buffer->usage != rhi::BufferUsage::Storage)
		{
			LATTICE_LOG_ERROR(Renderer, "Barrier on a buffer that is not a storage buffer (slot {})", handle.index);
			return;
		}

		if (!canUseStates(before, after))
			return;

		if constexpr (rhi::kChecksStates)
			_bufferStates.barrier(handle, before, after);

		// Not used yet in this list: D3D12 has put it back in COMMON since the list that left it in before.
		const D3D12_RESOURCE_STATES from = markUsed(handle) ? D3D12_RESOURCE_STATE_COMMON : toD3D12Buffer(before);
		barrier(buffer->resource.Get(), from, toD3D12Buffer(after));
	}

	void CommandList::barrier(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
	{
		// Nothing to wait for between two reads, and copies already run in order. D3D12 refuses such a transition.
		if (before == after && before != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
			return;

		D3D12_RESOURCE_BARRIER barrier{};
		if (before == D3D12_RESOURCE_STATE_UNORDERED_ACCESS && after == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
		{
			// Same state: only waits until the writes are done. A transition to the same state is an error.
			barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
			barrier.UAV.pResource = resource;
		}
		else
		{
			barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
			barrier.Transition.pResource = resource;
			barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			barrier.Transition.StateBefore = before;
			barrier.Transition.StateAfter = after;
		}
		_list->ResourceBarrier(1, &barrier);
	}

	bool CommandList::markUsed(rhi::BufferHandle buffer)
	{
		// A list uses a few dozen buffers at most: looking at them all is fast enough.
		if (std::find(_usedBuffers.begin(), _usedBuffers.end(), buffer) != _usedBuffers.end())
			return false;
		_usedBuffers.push_back(buffer);
		return true;
	}

	void CommandList::checkState(rhi::BufferHandle handle, rhi::StateSet accepted)
	{
		if constexpr (rhi::kChecksStates)
		{
			const Buffer* buffer = _device->buffer(handle);
			if (buffer != nullptr && buffer->usage == rhi::BufferUsage::Storage)
				_bufferStates.use(handle, accepted);
		}
	}

	void CommandList::checkStates(const Stage& stage)
	{
		if constexpr (rhi::kChecksStates)
		{
			using enum rhi::ResourceState;
			const rhi::StateSet read = stage.isCompute ? rhi::StateSet{ ShaderRead, ComputeRead } : rhi::StateSet{ ShaderRead };
			for (std::uint32_t left = stage.bindings.buffersRead; left != 0; left &= left - 1)
				checkState(_buffers[std::countr_zero(left)], read);
			for (std::uint32_t left = stage.bindings.storageBuffersUsed; left != 0; left &= left - 1)
				checkState(_storageBuffers[std::countr_zero(left)], { ShaderWrite });
			if (!stage.isCompute && _pipelineInstanceStride != 0)
				checkState(_instanceBuffer, read);
		}
	}

	bool CommandList::isGraphics(const char* call) const
	{
		if (_queue == rhi::QueueType::Graphics)
			return true;
		LATTICE_LOG_ERROR(Renderer, "{} ignored: a command list of the compute queue cannot draw", call);
		return false;
	}

	bool CommandList::canUseStates(rhi::ResourceState before, rhi::ResourceState after) const
	{
		if (_queue == rhi::QueueType::Graphics)
			return true;
		for (const rhi::ResourceState state : { before, after })
		{
			if (!kComputeStates.contains(state))
			{
				LATTICE_LOG_ERROR(Renderer, "Barrier ignored: a command list of the compute queue cannot use the {} state, only {}", rhi::toString(state), rhi::toString(kComputeStates));
				return false;
			}
		}
		return true;
	}

	void CommandList::clearRenderTarget(rhi::TextureHandle target, const math::Vec4& color)
	{
		if (!isGraphics("clearRenderTarget"))
			return;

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
		if (!isGraphics("clearDepth"))
			return;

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
		if (!isGraphics("setRenderTarget"))
			return;

		// A null target is allowed with a depth: the draws then only write depth.
		const bool depthOnly = target.isNull() && !depth.isNull();
		const Texture* resource = _device->texture(target);
		if (resource == nullptr && !depthOnly)
		{
			LATTICE_LOG_ERROR(Renderer, "Render target is a null or destroyed texture (slot {}, generation {})", target.index, target.generation);
			return;
		}
		if (resource != nullptr && resource->rtv.ptr == 0)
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

		_list->OMSetRenderTargets(resource ? 1 : 0, resource ? &resource->rtv : nullptr, FALSE, depthResource ? &depthResource->dsv : nullptr);
		_targetFormat = resource ? resource->format : rhi::Format::Unknown;
		_depthFormat = depthResource ? depthResource->format : rhi::Format::Unknown;
	}

	void CommandList::setViewport(const rhi::Viewport& viewport)
	{
		if (!isGraphics("setViewport"))
			return;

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
		if (!isGraphics("setScissor"))
			return;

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
		if (!isGraphics("setPipeline"))
			return;

		const Pipeline* pipeline = _device->pipeline(handle);
		if (pipeline == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a null or destroyed pipeline (slot {}, generation {})", handle.index, handle.generation);
			return;
		}

		setBindings(_draws, *pipeline);
		_pipelineReadsVertices = pipeline->readsVertices;
		_pipelineInstanceStride = pipeline->instanceStride;
		_pipelineTargetFormat = pipeline->renderTargetFormat;
		_pipelineDepthFormat = pipeline->depthFormat;
		_drawState = pipeline->pipelineState;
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

		// Bound now if the root signature set has this slot; else by the next setPipeline or
		// setComputePipeline.
		if (slot < _draws.bindings.constantSlots)
			setRootConstants(_draws, slot, allocation->gpu);
		if (slot < _dispatches.bindings.constantSlots)
			setRootConstants(_dispatches, slot, allocation->gpu);
	}

	void CommandList::setTexture(std::uint32_t slot, rhi::TextureHandle handle)
	{
		if (slot >= rhi::kMaxTextureSlots)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a texture at slot t{}: the last slot is t{}", slot, rhi::kMaxTextureSlots - 1);
			return;
		}
		const Texture* texture = _device->texture(handle);
		if (texture == nullptr || texture->srv.ptr == 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Set at slot t{} of a texture that is {}", slot, texture == nullptr ? "null or destroyed" : "a back buffer, which shaders cannot read");
			return;
		}

		if (_textures[slot] == handle)
			return;
		_textures[slot] = handle;
		_buffers[slot] = {};
		_draws.texturesChanged = true;
		_dispatches.texturesChanged = true;
	}

	void CommandList::setBuffer(std::uint32_t slot, rhi::BufferHandle handle)
	{
		if (slot >= rhi::kMaxTextureSlots)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a buffer at slot t{}: the last slot is t{}", slot, rhi::kMaxTextureSlots - 1);
			return;
		}
		const Buffer* buffer = _device->buffer(handle);
		if (buffer == nullptr || buffer->usage != rhi::BufferUsage::Storage)
		{
			LATTICE_LOG_ERROR(Renderer, "Set at slot t{} of a buffer that is {}", slot, buffer == nullptr ? "null or destroyed" : "not a storage buffer");
			return;
		}

		if (_buffers[slot] == handle)
			return;
		_buffers[slot] = handle;
		_textures[slot] = {};
		_draws.texturesChanged = true;
		_dispatches.texturesChanged = true;
	}

	void CommandList::setStorageBuffer(std::uint32_t slot, rhi::BufferHandle handle)
	{
		if (slot >= rhi::kMaxStorageSlots)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a buffer at slot u{}: the last slot is u{}", slot, rhi::kMaxStorageSlots - 1);
			return;
		}
		const Buffer* buffer = _device->buffer(handle);
		if (buffer == nullptr || buffer->usage != rhi::BufferUsage::Storage)
		{
			LATTICE_LOG_ERROR(Renderer, "Set at slot u{} of a buffer that is {}", slot, buffer == nullptr ? "null or destroyed" : "not a storage buffer");
			return;
		}

		if (_storageBuffers[slot] == handle)
			return;
		_storageBuffers[slot] = handle;
		_storageTextures[slot] = {};
		_dispatches.storageChanged = true;
	}

	void CommandList::setStorageTexture(std::uint32_t slot, rhi::TextureHandle handle, std::uint32_t level)
	{
		if (slot >= rhi::kMaxStorageSlots)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a texture at slot u{}: the last slot is u{}", slot, rhi::kMaxStorageSlots - 1);
			return;
		}
		const Texture* texture = _device->texture(handle);
		if (texture == nullptr || texture->uavs.empty())
		{
			LATTICE_LOG_ERROR(Renderer, "Set at slot u{} of a texture that is {}", slot, texture == nullptr ? "null or destroyed" : "not a storage texture");
			return;
		}
		if (level >= texture->uavs.size())
		{
			LATTICE_LOG_ERROR(Renderer, "Set at slot u{} of level {} of a texture that has {}", slot, level, texture->uavs.size());
			return;
		}

		const StorageTexture storage{ handle, level };
		if (_storageTextures[slot] == storage)
			return;
		_storageTextures[slot] = storage;
		_storageBuffers[slot] = {};
		_dispatches.storageChanged = true;
	}

	void CommandList::setSampler(std::uint32_t slot, rhi::SamplerHandle handle)
	{
		if (slot >= rhi::kMaxSamplerSlots)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a sampler at slot s{}: the last slot is s{}", slot, rhi::kMaxSamplerSlots - 1);
			return;
		}
		if (_device->sampler(handle) == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a null sampler at slot s{}", slot);
			return;
		}

		if (_samplers[slot] == handle)
			return;
		_samplers[slot] = handle;
		_draws.samplersChanged = true;
		_dispatches.samplersChanged = true;
	}

	void CommandList::setVertexBuffer(rhi::BufferHandle handle)
	{
		if (!isGraphics("setVertexBuffer"))
			return;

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
		if (!isGraphics("setIndexBuffer"))
			return;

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

	void CommandList::setInstanceBuffer(rhi::BufferHandle handle)
	{
		if (!isGraphics("setInstanceBuffer"))
			return;

		const Buffer* buffer = _device->buffer(handle);
		if (buffer == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a null or destroyed instance buffer (slot {}, generation {})", handle.index, handle.generation);
			return;
		}
		if ((buffer->usage != rhi::BufferUsage::Vertex && buffer->usage != rhi::BufferUsage::Storage) || buffer->stride == 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of an instance buffer that is not a vertex or storage buffer with a stride (slot {})", handle.index);
			return;
		}

		D3D12_VERTEX_BUFFER_VIEW view{};
		view.BufferLocation = buffer->resource->GetGPUVirtualAddress();
		view.SizeInBytes = buffer->size;
		view.StrideInBytes = buffer->stride;
		_list->IASetVertexBuffers(1, 1, &view);	// slot 1: the InputSlot of the perInstance attributes
		markUsed(handle);
		_instanceBuffer = handle;
		_instanceCount = buffer->size / buffer->stride;
		_instanceStride = buffer->stride;
	}

	bool CommandList::hasInstances(std::uint32_t instanceCount, std::uint32_t firstInstance) const
	{
		if (_pipelineInstanceStride == 0)
			return true;
		if (_instanceCount == 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: the pipeline reads an instance buffer, and no setInstanceBuffer set it");
			return false;
		}
		if (_instanceStride != _pipelineInstanceStride)
		{
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: an instance is {} bytes for the pipeline, and {} in the instance buffer", _pipelineInstanceStride, _instanceStride);
			return false;
		}
		// In 64 bits, as for the indices.
		if (static_cast<std::uint64_t>(firstInstance) + instanceCount > _instanceCount)
		{
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: {} instances from instance {}, the instance buffer has only {}", instanceCount, firstInstance, _instanceCount);
			return false;
		}
		return true;
	}

	bool CommandList::canDraw() const
	{
		if (!_draws.hasPipeline)
		{
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: no pipeline is set");
			return false;
		}

		// Undefined in D3D12, and only the debug layer would say it: the same goes for the depth below.
		if (_pipelineTargetFormat != _targetFormat)
		{
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: {}", _targetFormat == rhi::Format::Unknown
				? "no render target is set"
				: "the pipeline has another renderTargetFormat than the render target");
			return false;
		}
		if (_pipelineDepthFormat != _depthFormat)
		{
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: {}", _depthFormat == rhi::Format::Unknown
				? "the pipeline has a depthFormat, and no depth target is set"
				: "a depth target is set, and the pipeline has another depthFormat");
			return false;
		}

		return canUse(_draws);
	}

	void CommandList::setBindings(Stage& stage, const PipelineBindings& bindings)
	{
		// The root signature is set apart from the pipeline state: the constants bound to the list
		// stay bound across pipelines that share it. Another one forgets them: bind them again.
		if (bindings.rootSignature != stage.bindings.rootSignature)
		{
			if (stage.isCompute)
				_list->SetComputeRootSignature(bindings.rootSignature.Get());
			else
				_list->SetGraphicsRootSignature(bindings.rootSignature.Get());
			for (std::uint32_t slot = 0; slot < bindings.constantSlots; ++slot)
			{
				if (_constants[slot].gpu != 0)
					setRootConstants(stage, slot, _constants[slot].gpu);
			}
			stage.texturesChanged = true;
			stage.samplersChanged = true;
			stage.storageChanged = true;
		}

		// A table only holds the slots its pipeline uses: one that uses others needs its own.
		if (bindings.texturesRead != stage.bindings.texturesRead || bindings.buffersRead != stage.bindings.buffersRead)
			stage.texturesChanged = true;
		if (bindings.samplersRead != stage.bindings.samplersRead)
			stage.samplersChanged = true;
		if (bindings.storageBuffersUsed != stage.bindings.storageBuffersUsed || bindings.storageTexturesUsed != stage.bindings.storageTexturesUsed)
			stage.storageChanged = true;

		stage.bindings = bindings;
		stage.hasPipeline = true;
	}

	bool CommandList::canUse(const Stage& stage) const
	{
		const PipelineBindings& bindings = stage.bindings;
		const char* const what = stage.isCompute ? "Dispatch" : "Draw";

		// An unset root CBV makes the GPU read an invalid address: check every slot the shaders read.
		for (std::uint32_t slot = 0; slot < rhi::kMaxConstantBufferSlots; ++slot)
		{
			const std::uint32_t needed = bindings.constantSizes[slot];
			if (needed == 0)
				continue;
			if (_constants[slot].gpu == 0)
			{
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline reads b{}, and no setConstants set it", what, slot);
				return false;
			}
			if (_constants[slot].size < needed)
			{
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline reads {} bytes at b{}, setConstants set only {}", what, needed, slot, _constants[slot].size);
				return false;
			}
		}

		// Each round clears the lowest bit left: one round per slot used.
		for (std::uint32_t left = bindings.texturesRead; left != 0; left &= left - 1)
		{
			const int slot = std::countr_zero(left);
			const Texture* texture = _device->texture(_textures[slot]);
			if (texture == nullptr)
			{
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline reads t{}, and {}", what, slot, _textures[slot].isNull() ? "no setTexture set it" : "its texture is destroyed");
				return false;
			}
			// The GPU would read the view of one as the other.
			const bool readsCube = (bindings.cubesRead >> slot & 1) != 0;
			if (texture->isCube != readsCube)
			{
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline reads {} at t{}, and its texture is {}", what, readsCube ? "a cube" : "a flat texture", slot, readsCube ? "flat" : "a cube");
				return false;
			}
		}

		// The buffers of a mask, at the registers of a letter, with the bytes of an element in the shader.
		const auto hasBuffers = [&](std::uint32_t used, char letter, const char* setter, std::span<const rhi::BufferHandle> buffers, std::span<const std::uint32_t> strides) {
			for (std::uint32_t left = used; left != 0; left &= left - 1)
			{
				const int slot = std::countr_zero(left);
				const Buffer* buffer = _device->buffer(buffers[slot]);
				if (buffer == nullptr)
				{
					LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline uses {}{}, and {}{}", what, letter, slot,
						buffers[slot].isNull() ? "its buffer was not set with " : "its buffer is destroyed", buffers[slot].isNull() ? setter : "");
					return false;
				}
				// The GPU would use the stride of the buffer, and the shader read the wrong bytes.
				if (buffer->stride != strides[slot])
				{
					LATTICE_LOG_ERROR(Renderer, "{} skipped: the elements of {}{} are {} bytes in the shader, and {} in the buffer", what, letter, slot, strides[slot], buffer->stride);
					return false;
				}
			}
			return true;
		};
		if (!hasBuffers(bindings.buffersRead, 't', "setBuffer", _buffers, bindings.bufferStrides)
			|| !hasBuffers(bindings.storageBuffersUsed, 'u', "setStorageBuffer", _storageBuffers, bindings.storageStrides))
			return false;

		for (std::uint32_t left = bindings.storageTexturesUsed; left != 0; left &= left - 1)
		{
			const int slot = std::countr_zero(left);
			const rhi::TextureHandle texture = _storageTextures[slot].texture;
			const Texture* written = _device->texture(texture);
			if (written == nullptr)
			{
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline uses u{}, and {}", what, slot, texture.isNull() ? "its texture was not set with setStorageTexture" : "its texture is destroyed");
				return false;
			}
			const bool writesCube = (bindings.cubesWritten >> slot & 1) != 0;
			if (written->isCube != writesCube)
			{
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline writes {} at u{}, and its texture is {}", what, writesCube ? "a cube" : "a flat texture", slot, writesCube ? "flat" : "a cube");
				return false;
			}
		}

		for (std::uint32_t left = bindings.samplersRead; left != 0; left &= left - 1)
		{
			const int slot = std::countr_zero(left);
			if (_samplers[slot].isNull())
			{
				LATTICE_LOG_ERROR(Renderer, "{} skipped: the pipeline reads s{}, and no setSampler set it", what, slot);
				return false;
			}
		}

		return true;
	}

	bool CommandList::bindTables(Stage& stage)
	{
		checkStates(stage);

		const PipelineBindings& bindings = stage.bindings;
		if (stage.texturesChanged && bindings.textureSlots > 0)
		{
			// A slot no shader reads keeps ptr 0: a null view.
			std::array<D3D12_CPU_DESCRIPTOR_HANDLE, rhi::kMaxTextureSlots> views{};
			for (std::uint32_t left = bindings.texturesRead; left != 0; left &= left - 1)
			{
				const int slot = std::countr_zero(left);
				views[slot] = _device->texture(_textures[slot])->srv;
			}
			for (std::uint32_t left = bindings.buffersRead; left != 0; left &= left - 1)
			{
				const int slot = std::countr_zero(left);
				views[slot] = _device->buffer(_buffers[slot])->srv;
				markUsed(_buffers[slot]);
			}

			const std::optional<D3D12_GPU_DESCRIPTOR_HANDLE> table = _device->descriptors().textureTable(std::span(views).first(bindings.textureSlots));
			if (!table)
				return false;
			setRootTable(stage, bindings.textureParameter(), *table);
			stage.texturesChanged = false;
		}

		if (stage.samplersChanged && bindings.samplerSlots > 0)
		{
			// There is no null sampler: a slot no shader reads gets the first one read.
			std::array<Sampler, rhi::kMaxSamplerSlots> samplers{};
			samplers.fill(*_device->sampler(_samplers[std::countr_zero(bindings.samplersRead)]));
			for (std::uint32_t left = bindings.samplersRead; left != 0; left &= left - 1)
			{
				const int slot = std::countr_zero(left);
				samplers[slot] = *_device->sampler(_samplers[slot]);
			}

			const std::optional<D3D12_GPU_DESCRIPTOR_HANDLE> table = _device->descriptors().samplerTable(std::span(samplers).first(bindings.samplerSlots));
			if (!table)
				return false;
			setRootTable(stage, bindings.samplerParameter(), *table);
			stage.samplersChanged = false;
		}

		if (stage.storageChanged && bindings.storageSlots > 0)
		{
			std::array<D3D12_CPU_DESCRIPTOR_HANDLE, rhi::kMaxStorageSlots> views{};
			for (std::uint32_t left = bindings.storageBuffersUsed; left != 0; left &= left - 1)
			{
				const int slot = std::countr_zero(left);
				views[slot] = _device->buffer(_storageBuffers[slot])->uav;
				markUsed(_storageBuffers[slot]);
			}
			for (std::uint32_t left = bindings.storageTexturesUsed; left != 0; left &= left - 1)
			{
				const int slot = std::countr_zero(left);
				const StorageTexture& storage = _storageTextures[slot];
				views[slot] = _device->texture(storage.texture)->uavs[storage.level];
			}

			const std::optional<D3D12_GPU_DESCRIPTOR_HANDLE> table = _device->descriptors().storageTable(std::span(views).first(bindings.storageSlots));
			if (!table)
				return false;
			setRootTable(stage, bindings.storageParameter(), *table);
			stage.storageChanged = false;
		}
		return true;
	}

	void CommandList::setRootConstants(const Stage& stage, std::uint32_t slot, D3D12_GPU_VIRTUAL_ADDRESS gpu)
	{
		if (stage.isCompute)
			_list->SetComputeRootConstantBufferView(slot, gpu);
		else
			_list->SetGraphicsRootConstantBufferView(slot, gpu);
	}

	void CommandList::setRootTable(const Stage& stage, std::uint32_t parameter, D3D12_GPU_DESCRIPTOR_HANDLE table)
	{
		if (stage.isCompute)
			_list->SetComputeRootDescriptorTable(parameter, table);
		else
			_list->SetGraphicsRootDescriptorTable(parameter, table);
	}

	void CommandList::setComputePipeline(rhi::ComputePipelineHandle handle)
	{
		const ComputePipeline* pipeline = _device->computePipeline(handle);
		if (pipeline == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Set of a null or destroyed compute pipeline (slot {}, generation {})", handle.index, handle.generation);
			return;
		}

		setBindings(_dispatches, *pipeline);
		_dispatchState = pipeline->pipelineState;
	}

	bool CommandList::canDispatch() const
	{
		if (!_dispatches.hasPipeline)
		{
			LATTICE_LOG_ERROR(Renderer, "Dispatch skipped: no compute pipeline is set");
			return false;
		}
		return canUse(_dispatches);
	}

	void CommandList::dispatchIndirect(rhi::BufferHandle arguments, std::uint32_t offset)
	{
		if (!canDispatch())
			return;
		const Buffer* buffer = argumentBuffer(arguments, offset, sizeof(rhi::DispatchArguments), "Indirect dispatch");
		if (buffer == nullptr || !bindTables(_dispatches))
			return;

		setState(_dispatchState.Get());
		checkState(arguments, { rhi::ResourceState::IndirectArgument });
		_list->ExecuteIndirect(&_device->dispatchSignature(), 1, buffer->resource.Get(), offset, nullptr, 0);
		markUsed(arguments);
	}

	void CommandList::dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z)
	{
		if (!canDispatch())
			return;
		if (x > rhi::kMaxDispatchGroups || y > rhi::kMaxDispatchGroups || z > rhi::kMaxDispatchGroups)
		{
			LATTICE_LOG_ERROR(Renderer, "Dispatch skipped: {} x {} x {} groups, the most is {} in each direction", x, y, z, rhi::kMaxDispatchGroups);
			return;
		}
		// No work is not a mistake: a list computed by the engine may be empty. The debug layer warns about it.
		if (x == 0 || y == 0 || z == 0)
			return;
		if (!bindTables(_dispatches))
			return;

		setState(_dispatchState.Get());
		_list->Dispatch(x, y, z);
	}

	void CommandList::setState(ID3D12PipelineState* state)
	{
		if (state == _state)
			return;
		_state = state;
		_list->SetPipelineState(state);
	}

	void CommandList::draw(std::uint32_t vertexCount, std::uint32_t firstVertex)
	{
		if (!isGraphics("draw"))
			return;

		if (!canDraw())
			return;
		// SV_VertexID would start from 0 here, and from firstVertex on Vulkan (ADR-0027, section 4).
		if (!_pipelineReadsVertices && firstVertex != 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: it starts from vertex {}, it must be 0 for a pipeline that reads no vertex buffer", firstVertex);
			return;
		}
		if (!hasInstances(1, 0) || !bindTables(_draws))
			return;

		setState(_drawState.Get());
		// One instance: the vertices are drawn once.
		_list->DrawInstanced(vertexCount, 1, firstVertex, 0);
	}

	void CommandList::drawIndexed(std::uint32_t indexCount, std::uint32_t firstIndex, std::int32_t baseVertex, std::uint32_t instanceCount, std::uint32_t firstInstance)
	{
		if (!isGraphics("drawIndexed"))
			return;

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

		if (!hasInstances(instanceCount, firstInstance))
			return;
		// Nothing to draw is not a mistake, as for a dispatch.
		if (instanceCount == 0)
			return;
		if (!bindTables(_draws))
			return;

		setState(_drawState.Get());
		// baseVertex is added to every index read.
		_list->DrawIndexedInstanced(indexCount, instanceCount, firstIndex, baseVertex, firstInstance);
	}

	void CommandList::drawIndexedIndirect(rhi::BufferHandle arguments, std::uint32_t offset, std::uint32_t maxDraws, rhi::BufferHandle count, std::uint32_t countOffset)
	{
		if (!isGraphics("drawIndexedIndirect"))
			return;

		// The numbers are only known by the GPU: 0 instances from 0 checks the buffer, not its size.
		if (!canDraw() || !hasInstances(0, 0))
			return;
		if (_indexCount == 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Draw skipped: no index buffer is set");
			return;
		}
		if (maxDraws == 0)
			return;

		const Buffer* argumentsBuffer = argumentBuffer(arguments, offset, static_cast<std::uint64_t>(maxDraws) * sizeof(rhi::DrawIndexedArguments), "Indirect draw");
		if (argumentsBuffer == nullptr)
			return;
		const Buffer* countBuffer = nullptr;
		if (!count.isNull())
		{
			countBuffer = argumentBuffer(count, countOffset, sizeof(std::uint32_t), "Indirect draw count");
			if (countBuffer == nullptr)
				return;
		}

		if (!bindTables(_draws))
			return;
		setState(_drawState.Get());
		_list->ExecuteIndirect(&_device->drawIndexedSignature(), maxDraws, argumentsBuffer->resource.Get(), offset,
			countBuffer != nullptr ? countBuffer->resource.Get() : nullptr, countBuffer != nullptr ? countOffset : 0);
		checkState(arguments, { rhi::ResourceState::IndirectArgument });
		markUsed(arguments);
		if (countBuffer != nullptr)
		{
			checkState(count, { rhi::ResourceState::IndirectArgument });
			markUsed(count);
		}
	}

	rhi::ReadbackHandle CommandList::readTexture(rhi::TextureHandle handle, std::uint32_t level)
	{
		const Texture* texture = _device->texture(handle);
		if (texture == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Read of a null or destroyed texture (slot {}, generation {})", handle.index, handle.generation);
			return {};
		}
		if (texture->format != rhi::Format::RGBA8Unorm && texture->format != rhi::Format::RGBA8UnormSrgb && texture->format != rhi::Format::BGRA8UnormSrgb
			&& texture->format != rhi::Format::RGBA16Float && texture->format != rhi::Format::RG16Float && texture->format != rhi::Format::R32Float && texture->format != rhi::Format::R32Uint)
		{
			LATTICE_LOG_ERROR(Renderer, "Read of a texture whose format is not RGBA8, BGRA8UnormSrgb, RGBA16Float, RG16Float, R32Float or R32Uint (slot {})", handle.index);
			return {};
		}

		const D3D12_RESOURCE_DESC textureDesc = texture->resource->GetDesc();
		if (level >= textureDesc.MipLevels)
		{
			LATTICE_LOG_ERROR(Renderer, "Read of level {} of a texture that has {} (slot {})", level, textureDesc.MipLevels, handle.index);
			return {};
		}

		// A sampled texture is always in the state shaders need: it leaves it for the time of the copy.
		// The state of a render target or of a storage texture changes: the caller puts it in CopySource.
		const bool isSampled = texture->srv.ptr != 0 && texture->rtv.ptr == 0 && texture->uavs.empty();
		if (isSampled && _queue == rhi::QueueType::Compute)
		{
			LATTICE_LOG_ERROR(Renderer, "Read of a sampled texture in a command list of the compute queue, which cannot change its state (slot {})", handle.index);
			return {};
		}

		// How D3D12 lays the pixels out in a buffer: each row starts at a multiple of 256 bytes.
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
		UINT64 size = 0;
		_device->nativeDevice().GetCopyableFootprints(&textureDesc, level, 1, 0, &footprint, nullptr, nullptr, &size);

		Readback readback;
		readback.resource = createReadbackBuffer(_device->nativeDevice(), size);
		if (!readback.resource)
			return {};

		// From a texture, found by its level, to a buffer, described by the footprint.
		D3D12_TEXTURE_COPY_LOCATION source{};
		source.pResource = texture->resource.Get();
		source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		source.SubresourceIndex = level;

		D3D12_TEXTURE_COPY_LOCATION destination{};
		destination.pResource = readback.resource.Get();
		destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		destination.PlacedFootprint = footprint;

		D3D12_RESOURCE_BARRIER barrier{};
		barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		barrier.Transition.pResource = texture->resource.Get();
		barrier.Transition.Subresource = level;
		barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
		barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
		if (isSampled)
			_list->ResourceBarrier(1, &barrier);

		_list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);

		std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
		if (isSampled)
			_list->ResourceBarrier(1, &barrier);

		readback.format = texture->format;
		readback.width = footprint.Footprint.Width;
		readback.height = footprint.Footprint.Height;
		readback.rowPitch = footprint.Footprint.RowPitch;
		const rhi::ReadbackHandle added = _device->addReadback(std::move(readback));
		_readbacks.push_back(added);
		return added;
	}

	const Buffer* CommandList::storageBuffer(rhi::BufferHandle handle, std::uint32_t offset, std::uint64_t size, const char* verb) const
	{
		const Buffer* buffer = _device->buffer(handle);
		if (buffer == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "{} of a null or destroyed buffer (slot {}, generation {})", verb, handle.index, handle.generation);
			return nullptr;
		}
		if (buffer->usage != rhi::BufferUsage::Storage)
		{
			LATTICE_LOG_ERROR(Renderer, "{} of a buffer that is not a storage buffer (slot {})", verb, handle.index);
			return nullptr;
		}
		// In 64 bits: the sum of two large 32-bit numbers would wrap around and pass the check.
		if (size == 0 || offset + size > buffer->size)
		{
			LATTICE_LOG_ERROR(Renderer, "{} of {} bytes at byte {} of a buffer of {} bytes (slot {})", verb, size, offset, buffer->size, handle.index);
			return nullptr;
		}
		return buffer;
	}

	const Buffer* CommandList::argumentBuffer(rhi::BufferHandle handle, std::uint32_t offset, std::uint64_t size, const char* verb) const
	{
		if (offset % 4 != 0)
		{
			LATTICE_LOG_ERROR(Renderer, "{} from byte {} of a buffer: it must be a multiple of 4 (slot {})", verb, offset, handle.index);
			return nullptr;
		}
		return storageBuffer(handle, offset, size, verb);
	}

	void CommandList::updateBuffer(rhi::BufferHandle handle, std::uint32_t offset, const void* data, std::uint32_t size)
	{
		const Buffer* buffer = storageBuffer(handle, offset, size, "Update");
		if (buffer == nullptr)
			return;
		if (data == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Update of a buffer from a null pointer (slot {})", handle.index);
			return;
		}

		checkState(handle, { rhi::ResourceState::CopyDest });

		// Piece by piece: the allocator gives at most kMaxAllocation bytes at once.
		const std::byte* source = static_cast<const std::byte*>(data);
		std::uint32_t copied = 0;
		while (copied < size)
		{
			const std::uint32_t piece = std::min(size - copied, ConstantAllocator::kMaxAllocation);
			const std::optional<ConstantAllocator::Allocation> memory = _device->constants().allocate(piece);
			if (!memory)
				break;	// it logged why
			std::memcpy(memory->cpu, source + copied, piece);
			_list->CopyBufferRegion(buffer->resource.Get(), static_cast<UINT64>(offset) + copied, memory->resource, memory->offset, piece);
			copied += piece;
		}
		if (copied > 0)
			markUsed(handle);
	}

	rhi::ReadbackHandle CommandList::readBuffer(rhi::BufferHandle handle, std::uint32_t offset, std::uint32_t size)
	{
		const Buffer* buffer = storageBuffer(handle, offset, size, "Read");
		if (buffer == nullptr)
			return {};

		Readback readback;
		readback.resource = createReadbackBuffer(_device->nativeDevice(), size);
		if (!readback.resource)
			return {};
		checkState(handle, { rhi::ResourceState::CopySource });
		_list->CopyBufferRegion(readback.resource.Get(), 0, buffer->resource.Get(), offset, size);
		markUsed(handle);

		// One row of size bytes.
		readback.width = size;
		readback.height = 1;
		readback.rowPitch = size;
		const rhi::ReadbackHandle added = _device->addReadback(std::move(readback));
		_readbacks.push_back(added);
		return added;
	}

	const std::vector<rhi::ReadbackHandle>& CommandList::readbacks() const noexcept
	{
		return _readbacks;
	}

	const rhi::ListBufferStates& CommandList::bufferStates() const noexcept
	{
		return _bufferStates;
	}

	rhi::QueueType CommandList::queue() const noexcept
	{
		return _queue;
	}

	ID3D12GraphicsCommandList& CommandList::native() const noexcept
	{
		return *_list.Get();
	}
}
