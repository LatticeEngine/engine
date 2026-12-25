#include "D3D12/ConstantAllocator.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "Logging/Logger.h"

namespace lattice::d3d12 {
	ConstantAllocator::ConstantAllocator(ID3D12Device* device) noexcept
		: _device(device)
	{
	}

	std::optional<ConstantAllocator::Allocation> ConstantAllocator::allocate(std::uint32_t size)
	{
		if (size == 0) {
			LATTICE_LOG_ERROR(Renderer, "Could not allocate constants: their size is 0");
			return std::nullopt;
		}
		if (size > kMaxAllocation) {
			LATTICE_LOG_ERROR(Renderer, "Could not allocate {} bytes of constants: a constant buffer is at most {} bytes",
				size, kMaxAllocation);
			return std::nullopt;
		}

		// Round up to the next multiple of 256: kAlignment is a power of two.
		const std::uint32_t aligned = (size + kAlignment - 1) & ~(kAlignment - 1);

		// No page yet in this frame, or no room left in the current one: take another.
		if (_frame.empty() || _offset + aligned > kPageSize) {
			if (!_free.empty()) {
				_frame.push_back(std::move(_free.back()));
				_free.pop_back();
			}
			else {
				std::optional<Page> page = createPage();
				if (!page) {
					return std::nullopt;
				}
				_frame.push_back(std::move(*page));
			}
			_offset = 0;
		}

		Page& page = _frame.back();
		const Allocation allocation{
			page.cpu + _offset,
			page.gpu + _offset,
			aligned,
			page.resource.Get(),
			_offset,
		};
		_offset += aligned;
		return allocation;
	}

	void ConstantAllocator::retire(std::uint64_t fenceValue)
	{
		// Every page of the frame, the current one included: the next frame starts on a fresh page.
		for (Page& page : _frame) {
			page.fenceValue = fenceValue;
			_retired.push_back(std::move(page));
		}
		_frame.clear();
		_offset = 0;
	}

	void ConstantAllocator::releaseCompleted(std::uint64_t completedValue)
	{
		// The pages the GPU is done with go to the end, then move to the free list.
		const auto done = std::partition(_retired.begin(), _retired.end(),
			[completedValue](const Page& page) { return page.fenceValue > completedValue; });
		std::move(done, _retired.end(), std::back_inserter(_free));
		_retired.erase(done, _retired.end());
	}

	std::size_t ConstantAllocator::pageCount() const noexcept
	{
		return _frame.size() + _retired.size() + _free.size();
	}

	std::optional<ConstantAllocator::Page> ConstantAllocator::createPage()
	{
		D3D12_HEAP_PROPERTIES heap{};
		heap.Type = D3D12_HEAP_TYPE_UPLOAD;

		D3D12_RESOURCE_DESC desc{};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		desc.Width = kPageSize;
		desc.Height = 1;
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.Format = DXGI_FORMAT_UNKNOWN;
		desc.SampleDesc.Count = 1;
		desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

		Page page;
		HRESULT hr = _device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
			D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&page.resource));
		if (FAILED(hr)) {
			LATTICE_LOG_ERROR(Renderer, "Could not create a page of constants of {} bytes (HRESULT 0x{:08X})",
				kPageSize, static_cast<unsigned long>(hr));
			return std::nullopt;
		}

		// Mapped once, never unmapped: an upload heap allows it, and the pointer stays valid as long
		// as the resource lives. readRange {0, 0}: the CPU reads nothing back.
		const D3D12_RANGE readRange{0, 0};
		void* mapped = nullptr;
		hr = page.resource->Map(0, &readRange, &mapped);
		if (FAILED(hr)) {
			LATTICE_LOG_ERROR(Renderer, "Could not map a page of constants (HRESULT 0x{:08X})",
				static_cast<unsigned long>(hr));
			return std::nullopt;
		}

		page.resource->SetName(L"Lattice constants page");
		page.cpu = static_cast<std::byte*>(mapped);
		page.gpu = page.resource->GetGPUVirtualAddress();
		return page;
	}
}
