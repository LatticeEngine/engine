#include "D3D12/Queue.h"

#include "Logging/Logger.h"

namespace lattice::d3d12 {
	bool Queue::create(ID3D12Device& device, D3D12_COMMAND_LIST_TYPE type, const wchar_t* name)
	{
		D3D12_COMMAND_QUEUE_DESC desc{};
		desc.Type = type;

		HRESULT hr = device.CreateCommandQueue(&desc, IID_PPV_ARGS(&_queue));
		if (SUCCEEDED(hr))
			hr = device.CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&_frameFence));
		if (SUCCEEDED(hr))
			hr = device.CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&_syncFence));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create a D3D12 queue and its fences (type {}, HRESULT 0x{:08X})", static_cast<int>(type), static_cast<unsigned long>(hr));
			_queue.Reset();	// isCreated() is false
			return false;
		}

		_queue->SetName(name);
		_frameFence->SetName(L"Lattice frame fence");
		_syncFence->SetName(L"Lattice list fence");
		return true;
	}

	bool Queue::isCreated() const noexcept
	{
		return _queue != nullptr;
	}

	ID3D12CommandQueue& Queue::native() const noexcept
	{
		return *_queue.Get();
	}

	std::uint64_t Queue::execute(ID3D12CommandList& list)
	{
		ID3D12CommandList* lists[] = { &list };
		_queue->ExecuteCommandLists(1, lists);

		const HRESULT hr = _queue->Signal(_syncFence.Get(), _syncValue + 1);
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not signal the end of a command list (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return 0;
		}
		return ++_syncValue;
	}

	std::uint64_t Queue::lastList() const noexcept
	{
		return _syncValue;
	}

	void Queue::waitForList(const Queue& other, std::uint64_t list)
	{
		// Often done already: no need to stop the queue.
		if (other._syncFence->GetCompletedValue() >= list)
			return;

		const HRESULT hr = _queue->Wait(other._syncFence.Get(), list);
		if (FAILED(hr))
			LATTICE_LOG_ERROR(Renderer, "Could not make a queue wait for the other (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
	}

	bool Queue::endFrame(std::uint64_t frame)
	{
		const HRESULT hr = _queue->Signal(_frameFence.Get(), frame);
		if (FAILED(hr))
			LATTICE_LOG_ERROR(Renderer, "Could not signal the end of the frame (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
		return SUCCEEDED(hr);
	}

	std::uint64_t Queue::completedFrame() const
	{
		return _frameFence->GetCompletedValue();
	}

	void Queue::waitForFrame(std::uint64_t frame) const
	{
		if (_frameFence->GetCompletedValue() >= frame)
			return;

		// Without an event, the call itself blocks until the fence reaches the value.
		const HRESULT hr = _frameFence->SetEventOnCompletion(frame, nullptr);
		if (FAILED(hr))
			LATTICE_LOG_ERROR(Renderer, "Could not wait for the fence, the GPU is not waited for (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
	}
}
