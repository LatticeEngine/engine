#pragma once

#include <cstddef>
#include <cstring>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

// Reading a buffer of video memory from a test: the RHI only reads textures back.

namespace lattice::tests {
	// The bytes of buffer, copied by a queue made for the occasion. The device must be idle, and
	// buffer in the COMMON state. Empty on failure.
	inline std::vector<std::byte> readBuffer(ID3D12Device& device, ID3D12Resource& buffer)
	{
		using Microsoft::WRL::ComPtr;

		D3D12_RESOURCE_DESC desc = buffer.GetDesc();
		D3D12_HEAP_PROPERTIES heap{};
		heap.Type = D3D12_HEAP_TYPE_READBACK;
		D3D12_COMMAND_QUEUE_DESC queueDesc{};

		ComPtr<ID3D12Resource> copy;
		ComPtr<ID3D12CommandQueue> queue;
		ComPtr<ID3D12CommandAllocator> allocator;
		ComPtr<ID3D12GraphicsCommandList> list;
		ComPtr<ID3D12Fence> fence;
		if (FAILED(device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&copy)))
			|| FAILED(device.CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue)))
			|| FAILED(device.CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)))
			|| FAILED(device.CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)))
			|| FAILED(device.CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))))
			return {};

		list->CopyResource(copy.Get(), &buffer);
		if (FAILED(list->Close()))
			return {};
		ID3D12CommandList* lists[] = { list.Get() };
		queue->ExecuteCommandLists(1, lists);
		// A null event: SetEventOnCompletion itself waits.
		if (FAILED(queue->Signal(fence.Get(), 1)) || FAILED(fence->SetEventOnCompletion(1, nullptr)))
			return {};

		std::vector<std::byte> bytes(static_cast<std::size_t>(desc.Width));
		const D3D12_RANGE all{ 0, bytes.size() };
		void* mapped = nullptr;
		if (FAILED(copy->Map(0, &all, &mapped)))
			return {};
		std::memcpy(bytes.data(), mapped, bytes.size());
		const D3D12_RANGE none{ 0, 0 };
		copy->Unmap(0, &none);
		return bytes;
	}
}
