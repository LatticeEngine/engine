#include "D3D12/DescriptorHeaps.h"

#include <algorithm>

#include "Logging/Logger.h"

namespace lattice::d3d12 {
	namespace {
		// A heap of count places. Null on failure, after logging why.
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> createHeap(ID3D12Device& device, D3D12_DESCRIPTOR_HEAP_TYPE type, std::uint32_t count, bool shaderVisible, const wchar_t* name)
		{
			D3D12_DESCRIPTOR_HEAP_DESC desc{};
			desc.Type = type;
			desc.NumDescriptors = count;
			desc.Flags = shaderVisible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;

			Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap;
			const HRESULT hr = device.CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap));
			if (FAILED(hr))
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create a descriptor heap of {} places (HRESULT 0x{:08X})", count, static_cast<unsigned long>(hr));
				return nullptr;
			}
			heap->SetName(name);
			return heap;
		}
	}

	std::unique_ptr<DescriptorHeaps> DescriptorHeaps::create(ID3D12Device& device)
	{
		std::unique_ptr<DescriptorHeaps> heaps(new DescriptorHeaps());
		heaps->_device = &device;
		heaps->_viewSize = device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		heaps->_samplerSize = device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);

		heaps->_views = createHeap(device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kMaxViews + 2, false, L"Lattice views");
		heaps->_tables = createHeap(device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kTablePlacesPerFrame * rhi::kFramesInFlight, true, L"Lattice view tables");
		heaps->_samplers = createHeap(device, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, kSamplerPlaces, true, L"Lattice sampler tables");
		if (!heaps->_views || !heaps->_tables || !heaps->_samplers)
			return nullptr;

		// Every place starts free, but the last two.
		heaps->_freeViews.reserve(kMaxViews);
		for (std::uint32_t place = 0; place < kMaxViews; ++place)
			heaps->_freeViews.push_back(cpuAt(*heaps->_views.Get(), place, heaps->_viewSize));
		heaps->_nullView = cpuAt(*heaps->_views.Get(), kMaxViews, heaps->_viewSize);
		heaps->_nullStorageView = cpuAt(*heaps->_views.Get(), kMaxViews + 1, heaps->_viewSize);

		// A view of no texture still needs a format and a dimension.
		D3D12_SHADER_RESOURCE_VIEW_DESC nullDesc{};
		nullDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		nullDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		nullDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		nullDesc.Texture2D.MipLevels = 1;
		device.CreateShaderResourceView(nullptr, &nullDesc, heaps->_nullView);

		D3D12_UNORDERED_ACCESS_VIEW_DESC nullStorageDesc{};
		nullStorageDesc.Format = DXGI_FORMAT_R32_UINT;
		nullStorageDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		device.CreateUnorderedAccessView(nullptr, nullptr, &nullStorageDesc, heaps->_nullStorageView);
		return heaps;
	}

	D3D12_CPU_DESCRIPTOR_HANDLE DescriptorHeaps::takeView()
	{
		if (_freeViews.empty())
			return {};
		const D3D12_CPU_DESCRIPTOR_HANDLE view = _freeViews.back();
		_freeViews.pop_back();
		return view;
	}

	D3D12_CPU_DESCRIPTOR_HANDLE DescriptorHeaps::addView(ID3D12Resource& texture, DXGI_FORMAT format, bool isCube)
	{
		const D3D12_CPU_DESCRIPTOR_HANDLE view = takeView();
		if (view.ptr == 0)
			return view;

		D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
		desc.Format = format != DXGI_FORMAT_UNKNOWN ? format : texture.GetDesc().Format;
		desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		// Each dimension has its own part of a union.
		if (isCube)
		{
			desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
			desc.TextureCube.MipLevels = static_cast<UINT>(-1);
		}
		else
		{
			desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			desc.Texture2D.MipLevels = static_cast<UINT>(-1);	// all of them
		}
		_device->CreateShaderResourceView(&texture, &desc, view);
		return view;
	}

	D3D12_CPU_DESCRIPTOR_HANDLE DescriptorHeaps::addBufferView(ID3D12Resource& buffer, std::uint32_t count, std::uint32_t stride)
	{
		const D3D12_CPU_DESCRIPTOR_HANDLE view = takeView();
		if (view.ptr == 0)
			return view;

		// Unlike a texture, a buffer does not know what it holds. Unknown: a struct has no format.
		D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
		desc.Format = DXGI_FORMAT_UNKNOWN;
		desc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
		desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		desc.Buffer.NumElements = count;
		desc.Buffer.StructureByteStride = stride;
		_device->CreateShaderResourceView(&buffer, &desc, view);
		return view;
	}

	D3D12_CPU_DESCRIPTOR_HANDLE DescriptorHeaps::addStorageView(ID3D12Resource& buffer, std::uint32_t count, std::uint32_t stride)
	{
		const D3D12_CPU_DESCRIPTOR_HANDLE view = takeView();
		if (view.ptr == 0)
			return view;

		D3D12_UNORDERED_ACCESS_VIEW_DESC desc{};
		desc.Format = DXGI_FORMAT_UNKNOWN;
		desc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
		desc.Buffer.NumElements = count;
		desc.Buffer.StructureByteStride = stride;
		_device->CreateUnorderedAccessView(&buffer, nullptr, &desc, view);	// nullptr: no counter
		return view;
	}

	D3D12_CPU_DESCRIPTOR_HANDLE DescriptorHeaps::addStorageTextureView(ID3D12Resource& texture, std::uint32_t level, bool isCube)
	{
		const D3D12_CPU_DESCRIPTOR_HANDLE view = takeView();
		if (view.ptr == 0)
			return view;

		D3D12_UNORDERED_ACCESS_VIEW_DESC desc{};
		desc.Format = texture.GetDesc().Format;
		if (isCube)	// there is no cube to write, only an array
		{
			desc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
			desc.Texture2DArray.MipSlice = level;
			desc.Texture2DArray.ArraySize = 6;
		}
		else
		{
			desc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
			desc.Texture2D.MipSlice = level;
		}
		_device->CreateUnorderedAccessView(&texture, nullptr, &desc, view);
		return view;
	}

	void DescriptorHeaps::removeView(D3D12_CPU_DESCRIPTOR_HANDLE view)
	{
		_freeViews.push_back(view);
	}

	void DescriptorHeaps::beginFrame(std::uint32_t frameIndex) noexcept
	{
		_frameStart = frameIndex * kTablePlacesPerFrame;
		_frameUsed = 0;
	}

	std::optional<D3D12_GPU_DESCRIPTOR_HANDLE> DescriptorHeaps::textureTable(std::span<const D3D12_CPU_DESCRIPTOR_HANDLE> views)
	{
		return table(views, _nullView);
	}

	std::optional<D3D12_GPU_DESCRIPTOR_HANDLE> DescriptorHeaps::storageTable(std::span<const D3D12_CPU_DESCRIPTOR_HANDLE> views)
	{
		return table(views, _nullStorageView);
	}

	std::optional<D3D12_GPU_DESCRIPTOR_HANDLE> DescriptorHeaps::table(std::span<const D3D12_CPU_DESCRIPTOR_HANDLE> views, D3D12_CPU_DESCRIPTOR_HANDLE nullView)
	{
		const std::uint32_t count = static_cast<std::uint32_t>(views.size());
		if (count > kTablePlacesPerFrame - _frameUsed)
		{
			LATTICE_LOG_ERROR(Renderer, "No place left for the textures and buffers of a draw or a dispatch: a frame has {} in all", kTablePlacesPerFrame);
			return std::nullopt;
		}

		const std::uint32_t first = _frameStart + _frameUsed;
		_frameUsed += count;
		for (std::uint32_t i = 0; i < count; ++i)
		{
			const D3D12_CPU_DESCRIPTOR_HANDLE source = views[i].ptr != 0 ? views[i] : nullView;
			_device->CopyDescriptorsSimple(1, cpuAt(*_tables.Get(), first + i, _viewSize), source, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		}
		return gpuAt(*_tables.Get(), first, _viewSize);
	}

	std::optional<D3D12_GPU_DESCRIPTOR_HANDLE> DescriptorHeaps::samplerTable(std::span<const Sampler> samplers)
	{
		// A few tables at most: looking at each one is fast enough.
		for (const SamplerTable& table : _samplerTables)
		{
			if (std::ranges::equal(table.samplers, samplers, {}, {}, &Sampler::desc))
				return table.gpu;
		}

		const std::uint32_t count = static_cast<std::uint32_t>(samplers.size());
		if (count > kSamplerPlaces - _samplersUsed)
		{
			LATTICE_LOG_ERROR(Renderer, "No place left for the samplers of a draw: too many different combinations of samplers, their {} places are taken", kSamplerPlaces);
			return std::nullopt;
		}

		SamplerTable table;
		table.gpu = gpuAt(*_samplers.Get(), _samplersUsed, _samplerSize);
		for (const Sampler& sampler : samplers)
		{
			_device->CreateSampler(&sampler.native, cpuAt(*_samplers.Get(), _samplersUsed, _samplerSize));
			++_samplersUsed;
			table.samplers.push_back(sampler.desc);
		}
		_samplerTables.push_back(std::move(table));
		return _samplerTables.back().gpu;
	}

	void DescriptorHeaps::bind(ID3D12GraphicsCommandList& list) const
	{
		ID3D12DescriptorHeap* heaps[] = { _tables.Get(), _samplers.Get() };
		list.SetDescriptorHeaps(2, heaps);
	}

	D3D12_CPU_DESCRIPTOR_HANDLE DescriptorHeaps::cpuAt(ID3D12DescriptorHeap& heap, std::uint32_t place, std::uint32_t placeSize) noexcept
	{
		D3D12_CPU_DESCRIPTOR_HANDLE handle = heap.GetCPUDescriptorHandleForHeapStart();
		handle.ptr += static_cast<SIZE_T>(place) * placeSize;
		return handle;
	}

	D3D12_GPU_DESCRIPTOR_HANDLE DescriptorHeaps::gpuAt(ID3D12DescriptorHeap& heap, std::uint32_t place, std::uint32_t placeSize) noexcept
	{
		D3D12_GPU_DESCRIPTOR_HANDLE handle = heap.GetGPUDescriptorHandleForHeapStart();
		handle.ptr += static_cast<UINT64>(place) * placeSize;
		return handle;
	}
}
