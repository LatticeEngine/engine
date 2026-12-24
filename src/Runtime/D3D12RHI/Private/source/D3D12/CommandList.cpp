#include "D3D12/CommandList.h"

#include <bit>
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
			case rhi::ResourceState::Common:		return D3D12_RESOURCE_STATE_COMMON;
			case rhi::ResourceState::DepthWrite:	return D3D12_RESOURCE_STATE_DEPTH_WRITE;
			case rhi::ResourceState::CopySource:	return D3D12_RESOURCE_STATE_COPY_SOURCE;
			case rhi::ResourceState::ShaderRead:	return D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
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
		_textures = {};
		_samplers = {};
		_texturesChanged = true;
		_samplersChanged = true;
		_textureSlots = 0;
		_samplerSlots = 0;
		_texturesRead = 0;
		_samplersRead = 0;
		_indexCount = 0;
		_readbacks.clear();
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
		_targetFormat = resource->format;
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
			_texturesChanged = true;
			_samplersChanged = true;
		}

		// A table only holds the slots its pipeline reads: one that reads others needs its own.
		if (pipeline->texturesRead != _texturesRead)
			_texturesChanged = true;
		if (pipeline->samplersRead != _samplersRead)
			_samplersChanged = true;
		_textureSlots = pipeline->textureSlots;
		_samplerSlots = pipeline->samplerSlots;
		_texturesRead = pipeline->texturesRead;
		_samplersRead = pipeline->samplersRead;
		_textureParameter = pipeline->textureParameter();
		_samplerParameter = pipeline->samplerParameter();

		_hasPipeline = true;
		_pipelineSlots = pipeline->constantSlots;
		_pipelineSizes = pipeline->constantSizes;
		_pipelineTargetFormat = pipeline->renderTargetFormat;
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
			LATTICE_LOG_ERROR(Renderer, "Set at slot t{} of a texture that is {}", slot, texture == nullptr ? "null or destroyed" : "a depth target or a back buffer, which shaders cannot read");
			return;
		}

		if (_textures[slot] == handle)
			return;
		_textures[slot] = handle;
		_texturesChanged = true;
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
		_samplersChanged = true;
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

		// Each round clears the lowest bit left: one round per slot read.
		for (std::uint32_t left = _texturesRead; left != 0; left &= left - 1)
		{
			const int slot = std::countr_zero(left);
			if (_device->texture(_textures[slot]) == nullptr)
			{
				LATTICE_LOG_ERROR(Renderer, "Draw skipped: the pipeline reads t{}, and {}", slot, _textures[slot].isNull() ? "no setTexture set it" : "its texture is destroyed");
				return false;
			}
		}
		for (std::uint32_t left = _samplersRead; left != 0; left &= left - 1)
		{
			const int slot = std::countr_zero(left);
			if (_samplers[slot].isNull())
			{
				LATTICE_LOG_ERROR(Renderer, "Draw skipped: the pipeline reads s{}, and no setSampler set it", slot);
				return false;
			}
		}

		return true;
	}

	bool CommandList::bindTables()
	{
		if (_texturesChanged && _textureSlots > 0)
		{
			// A slot no shader reads keeps ptr 0: a null view.
			std::array<D3D12_CPU_DESCRIPTOR_HANDLE, rhi::kMaxTextureSlots> views{};
			for (std::uint32_t left = _texturesRead; left != 0; left &= left - 1)
			{
				const int slot = std::countr_zero(left);
				views[slot] = _device->texture(_textures[slot])->srv;
			}

			const std::optional<D3D12_GPU_DESCRIPTOR_HANDLE> table = _device->descriptors().textureTable(std::span(views).first(_textureSlots));
			if (!table)
				return false;
			_list->SetGraphicsRootDescriptorTable(_textureParameter, *table);
			_texturesChanged = false;
		}

		if (_samplersChanged && _samplerSlots > 0)
		{
			// There is no null sampler: a slot no shader reads gets the first one read.
			std::array<Sampler, rhi::kMaxSamplerSlots> samplers{};
			samplers.fill(*_device->sampler(_samplers[std::countr_zero(_samplersRead)]));
			for (std::uint32_t left = _samplersRead; left != 0; left &= left - 1)
			{
				const int slot = std::countr_zero(left);
				samplers[slot] = *_device->sampler(_samplers[slot]);
			}

			const std::optional<D3D12_GPU_DESCRIPTOR_HANDLE> table = _device->descriptors().samplerTable(std::span(samplers).first(_samplerSlots));
			if (!table)
				return false;
			_list->SetGraphicsRootDescriptorTable(_samplerParameter, *table);
			_samplersChanged = false;
		}
		return true;
	}

	void CommandList::draw(std::uint32_t vertexCount, std::uint32_t firstVertex)
	{
		if (!canDraw() || !bindTables())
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

		if (!bindTables())
			return;

		// One instance; baseVertex is added to every index read.
		_list->DrawIndexedInstanced(indexCount, 1, firstIndex, baseVertex, 0);
	}

	rhi::ReadbackHandle CommandList::readTexture(rhi::TextureHandle handle, std::uint32_t level)
	{
		const Texture* texture = _device->texture(handle);
		if (texture == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "Read of a null or destroyed texture (slot {}, generation {})", handle.index, handle.generation);
			return {};
		}
		if (texture->format != rhi::Format::RGBA8Unorm && texture->format != rhi::Format::RGBA8UnormSrgb && texture->format != rhi::Format::RGBA16Float)
		{
			LATTICE_LOG_ERROR(Renderer, "Read of a texture whose format is neither RGBA8 nor RGBA16Float (slot {})", handle.index);
			return {};
		}

		const D3D12_RESOURCE_DESC textureDesc = texture->resource->GetDesc();
		if (level >= textureDesc.MipLevels)
		{
			LATTICE_LOG_ERROR(Renderer, "Read of level {} of a texture that has {} (slot {})", level, textureDesc.MipLevels, handle.index);
			return {};
		}

		// How D3D12 lays the pixels out in a buffer: each row starts at a multiple of 256 bytes.
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
		UINT64 size = 0;
		_device->nativeDevice().GetCopyableFootprints(&textureDesc, level, 1, 0, &footprint, nullptr, nullptr, &size);

		// Readback heap: the GPU writes it, the CPU reads it.
		D3D12_HEAP_PROPERTIES heap{};
		heap.Type = D3D12_HEAP_TYPE_READBACK;

		D3D12_RESOURCE_DESC bufferDesc{};
		bufferDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		bufferDesc.Width = size;
		bufferDesc.Height = 1;
		bufferDesc.DepthOrArraySize = 1;
		bufferDesc.MipLevels = 1;
		bufferDesc.Format = DXGI_FORMAT_UNKNOWN;
		bufferDesc.SampleDesc.Count = 1;
		bufferDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

		Readback readback;
		const HRESULT hr = _device->nativeDevice().CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback.resource));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create a readback buffer of {} bytes (HRESULT 0x{:08X})", size, static_cast<unsigned long>(hr));
			return {};
		}

		// From a texture, found by its level, to a buffer, described by the footprint.
		D3D12_TEXTURE_COPY_LOCATION source{};
		source.pResource = texture->resource.Get();
		source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		source.SubresourceIndex = level;

		D3D12_TEXTURE_COPY_LOCATION destination{};
		destination.pResource = readback.resource.Get();
		destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		destination.PlacedFootprint = footprint;

		// A sampled texture is always in the state shaders need: it leaves it for the time of the copy.
		// The state of a render target changes: the caller puts it in CopySource.
		const bool isSampled = texture->srv.ptr != 0 && texture->rtv.ptr == 0;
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

	const std::vector<rhi::ReadbackHandle>& CommandList::readbacks() const noexcept
	{
		return _readbacks;
	}

	ID3D12GraphicsCommandList& CommandList::native() const noexcept
	{
		return *_list.Get();
	}
}
