#include "D3D12/Uploader.h"

#include <array>
#include <cassert>
#include <cstring>
#include <utility>

#include "Logging/Logger.h"

namespace lattice::d3d12 {
	Uploader::Uploader(ID3D12Device* device) noexcept
		: _device(device)
	{
	}

	bool Uploader::upload(ID3D12Resource& buffer, const void* data, std::uint64_t size, std::uint64_t offset)
	{
		std::byte* mapped = nullptr;
		Microsoft::WRL::ComPtr<ID3D12Resource> staging = createStaging(size, mapped);
		if (!staging || !open())
			return false;
		std::memcpy(mapped, data, static_cast<std::size_t>(size));

		// No barrier: a buffer in the COMMON state can be copied to, and goes back to COMMON once the
		// list has run. It can then be read as vertices or indices the same way.
		_list->CopyBufferRegion(&buffer, offset, staging.Get(), 0, size);
		_current->staging.push_back(std::move(staging));
		return true;
	}

	bool Uploader::upload(ID3D12Resource& texture, std::span<const rhi::TextureLevel> levels)
	{
		// How D3D12 lays the levels out, one after the other, in a buffer: each row starts at a
		// multiple of 256 bytes, each level at a multiple of 512.
		constexpr std::size_t kMaxLevels = rhi::maxTextureLevels(rhi::kMaxTextureSize, rhi::kMaxTextureSize);
		assert(levels.size() <= kMaxLevels);
		const UINT count = static_cast<UINT>(levels.size());
		const D3D12_RESOURCE_DESC desc = texture.GetDesc();
		std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT, kMaxLevels> footprints{};
		std::array<UINT, kMaxLevels> rowCounts{};
		std::array<UINT64, kMaxLevels> rowSizes{};
		UINT64 size = 0;
		_device->GetCopyableFootprints(&desc, 0, count, 0, footprints.data(), rowCounts.data(), rowSizes.data(), &size);

		std::byte* mapped = nullptr;
		Microsoft::WRL::ComPtr<ID3D12Resource> staging = createStaging(size, mapped);
		if (!staging || !open())
			return false;

		for (UINT level = 0; level < count; ++level)
		{
			// Row by row: the rows of the image and those of the buffer are not spaced the same way.
			const std::size_t rowSize = static_cast<std::size_t>(rowSizes[level]);
			const std::size_t sourcePitch = levels[level].rowPitch != 0 ? levels[level].rowPitch : rowSize;
			const std::size_t stagingPitch = footprints[level].Footprint.RowPitch;
			const std::byte* source = static_cast<const std::byte*>(levels[level].data);
			std::byte* destination = mapped + footprints[level].Offset;
			for (UINT row = 0; row < rowCounts[level]; ++row)
				std::memcpy(destination + row * stagingPitch, source + row * sourcePitch, rowSize);

			// From the buffer, described by the footprint, to the texture, found by its level.
			D3D12_TEXTURE_COPY_LOCATION from{};
			from.pResource = staging.Get();
			from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
			from.PlacedFootprint = footprints[level];

			D3D12_TEXTURE_COPY_LOCATION to{};
			to.pResource = &texture;
			to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
			to.SubresourceIndex = level;
			_list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
		}

		// Unlike a buffer, a texture needs a barrier before shaders read it.
		D3D12_RESOURCE_BARRIER barrier{};
		barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		barrier.Transition.pResource = &texture;
		barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
		barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
		_list->ResourceBarrier(1, &barrier);

		_current->staging.push_back(std::move(staging));
		return true;
	}

	ID3D12CommandList* Uploader::close()
	{
		if (!_current)
			return nullptr;

		const HRESULT hr = _list->Close();
		if (FAILED(hr))
		{
			// Nothing was sent: the batch can go at once.
			LATTICE_LOG_ERROR(Renderer, "Could not close the list of copies, {} resources stay empty (HRESULT 0x{:08X})", _current->staging.size(), static_cast<unsigned long>(hr));
			_current.reset();
			return nullptr;
		}
		return _list.Get();
	}

	void Uploader::retire(std::uint64_t fenceValue)
	{
		if (!_current)
			return;

		_current->fenceValue = fenceValue;
		_retired.push_back(std::move(*_current));
		_current.reset();
	}

	void Uploader::releaseCompleted(std::uint64_t completedValue)
	{
		std::erase_if(_retired, [&](Batch& batch) {
			if (batch.fenceValue > completedValue)
				return false;
			_free.push_back(std::move(batch.allocator));
			return true;	// its staging buffers go with it
		});
	}

	std::size_t Uploader::retiredCount() const noexcept
	{
		return _retired.size();
	}

	std::size_t Uploader::allocatorCount() const noexcept
	{
		return _retired.size() + _free.size() + (_current ? 1 : 0);
	}

	bool Uploader::open()
	{
		if (_current)
			return true;

		// An allocator the GPU is done with, or a new one.
		Batch batch;
		HRESULT hr = S_OK;
		if (!_free.empty())
		{
			batch.allocator = std::move(_free.back());
			_free.pop_back();
			hr = batch.allocator->Reset();
		}
		else
		{
			hr = _device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&batch.allocator));
		}
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not get a command allocator for the copies (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return false;
		}

		// A new list is open already; the next times, a reset opens it again.
		if (_list)
			hr = _list->Reset(batch.allocator.Get(), nullptr);
		else
			hr = _device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, batch.allocator.Get(), nullptr, IID_PPV_ARGS(&_list));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not open the list of copies (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return false;
		}

		_list->SetName(L"Lattice copies");
		_current = std::move(batch);
		return true;
	}

	Microsoft::WRL::ComPtr<ID3D12Resource> Uploader::createStaging(std::uint64_t size, std::byte*& mapped)
	{
		D3D12_HEAP_PROPERTIES heap{};
		heap.Type = D3D12_HEAP_TYPE_UPLOAD;

		D3D12_RESOURCE_DESC desc{};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		desc.Width = size;
		desc.Height = 1;
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.Format = DXGI_FORMAT_UNKNOWN;
		desc.SampleDesc.Count = 1;
		desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

		Microsoft::WRL::ComPtr<ID3D12Resource> staging;
		HRESULT hr = _device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&staging));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create a staging buffer of {} bytes (HRESULT 0x{:08X})", size, static_cast<unsigned long>(hr));
			return nullptr;
		}

		// readRange {0, 0}: the CPU reads nothing back.
		const D3D12_RANGE readRange{ 0, 0 };
		void* address = nullptr;
		hr = staging->Map(0, &readRange, &address);
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not map a staging buffer (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return nullptr;
		}
		// Never unmapped: an upload heap allows it, and the release of the buffer does it.
		mapped = static_cast<std::byte*>(address);
		staging->SetName(L"Lattice staging buffer");
		return staging;
	}
}
