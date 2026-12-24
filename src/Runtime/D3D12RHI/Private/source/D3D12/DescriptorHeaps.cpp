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

		heaps->_views = createHeap(device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kMaxTextures + 1, false, L"Lattice texture views");
		heaps->_tables = createHeap(device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kTablePlacesPerFrame * rhi::kFramesInFlight, true, L"Lattice texture tables");
		heaps->_samplers = createHeap(device, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, kSamplerPlaces, true, L"Lattice sampler tables");
		if (!heaps->_views || !heaps->_tables || !heaps->_samplers)
			return nullptr;

		// Every place starts free, but the last one.
		heaps->_freeViews.reserve(kMaxTextures);
		for (std::uint32_t place = 0; place < kMaxTextures; ++place)
			heaps->_freeViews.push_back(cpuAt(*heaps->_views.Get(), place, heaps->_viewSize));
		heaps->_nullView = cpuAt(*heaps->_views.Get(), kMaxTextures, heaps->_viewSize);

		// A view of no texture still needs a format and a dimension.
		D3D12_SHADER_RESOURCE_VIEW_DESC nullDesc{};
		nullDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		nullDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		nullDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		nullDesc.Texture2D.MipLevels = 1;
		device.CreateShaderResourceView(nullptr, &nullDesc, heaps->_nullView);
		return heaps;
	}

	D3D12_CPU_DESCRIPTOR_HANDLE DescriptorHeaps::addView(ID3D12Resource& texture)
	{
		if (_freeViews.empty())
			return {};

		const D3D12_CPU_DESCRIPTOR_HANDLE view = _freeViews.back();
		_freeViews.pop_back();
		_device->CreateShaderResourceView(&texture, nullptr, view);	// nullptr: all of it, in its format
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
		const std::uint32_t count = static_cast<std::uint32_t>(views.size());
		if (count > kTablePlacesPerFrame - _frameUsed)
		{
			LATTICE_LOG_ERROR(Renderer, "No place left for the textures of a draw: a frame has {} in all", kTablePlacesPerFrame);
			return std::nullopt;
		}

		const std::uint32_t first = _frameStart + _frameUsed;
		_frameUsed += count;
		for (std::uint32_t i = 0; i < count; ++i)
		{
			const D3D12_CPU_DESCRIPTOR_HANDLE source = views[i].ptr != 0 ? views[i] : _nullView;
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
