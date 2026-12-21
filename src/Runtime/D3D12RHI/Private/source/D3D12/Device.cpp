#include "D3D12/Device.h"

#include <utility>

#include "Logging/Logger.h"
#include "D3D12/CommandList.h"
#include "RHI/SwapChain.h"
#include "D3D12/SwapChain.h"
#include "Platform/Window.h"

namespace lattice::d3d12 {
	bool Device::enableDebugLayer() 
	{
#ifdef NDEBUG
		return true;
#else
		Microsoft::WRL::ComPtr<ID3D12Debug> debug;
		const HRESULT hr = D3D12GetDebugInterface(IID_PPV_ARGS(&debug));
		if (FAILED(hr))
		{
			LATTICE_LOG_WARN(Renderer, "D3D12 debug layer unavailable (HRESULT 0x{:08X}): install the Windows optional feature \"Graphics Tools\" to get its messages", static_cast<unsigned long>(hr));
			return true;
		}

		debug->EnableDebugLayer();
		LATTICE_LOG_INFO(Renderer, "D3D12 debug layer enabled");
		return true;
#endif // NDEBUG
	}

	bool Device::pickAdapter()
	{
		const HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&_factory));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the DXGI factory (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return false;
		}

		// The adapters from the most to the least powerful, until DXGI has no more of them.
		for (UINT index = 0; ; ++index) 
		{
			Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
			const HRESULT found = _factory->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter));
			if (found == DXGI_ERROR_NOT_FOUND) 
			{
				break;
			}

			DXGI_ADAPTER_DESC1 desc{};
			const HRESULT described = adapter->GetDesc1(&desc);
			if ((FAILED(described)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
				continue;

			const HRESULT supported = D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, __uuidof(ID3D12Device), nullptr);
			if (SUCCEEDED(supported))
			{
				_adapter = adapter;
				break;
			}
		}

		if (!_adapter)
		{
			LATTICE_LOG_ERROR(Renderer, "No GPU supports Direct3D 12 at feature level 12_0");
			return false;
		}

		DXGI_ADAPTER_DESC1 desc{};
		const HRESULT described = _adapter->GetDesc1(&desc);
		if (FAILED(described))
		{
			_adapterName = "Unknown adapter";
		}
		else
		{
			// UTF-16 (Windows) to UTF-8: a first call for the size, a second one for the text.
			const int size = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, nullptr, 0, nullptr, nullptr);
			if (size <= 0)
			{
				_adapterName = "Unknown adapter";
			}
			else
			{
				_adapterName.resize(static_cast<std::size_t>(size));
				WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, _adapterName.data(), size, nullptr, nullptr);
				_adapterName.resize(static_cast<std::size_t>(size) - 1);	// drop the final '\0'
			}
		}

		LATTICE_LOG_INFO(Renderer, "GPU: {}", _adapterName);
		return true;
	}

	bool Device::createDevice()
	{
		const HRESULT hr = D3D12CreateDevice(_adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&_device));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the D3D12 device (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return false;
		}

		_device->SetName(L"Lattice device");
		return true;
	}

	bool Device::createQueue() 
	{
		D3D12_COMMAND_QUEUE_DESC desc{};
		desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;

		const HRESULT hr = _device->CreateCommandQueue(&desc, IID_PPV_ARGS(&_queue));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the D3D12 graphics queue (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return false;
		}

		_queue->SetName(L"Lattice graphics queue");
		return true;
	}

	bool Device::createFence()
	{
		const HRESULT hr = _device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&_fence));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the D3D12 fence (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return false;
		}

		_fence->SetName(L"Lattice fence");
		_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		if (!_fenceEvent)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the fence event (Windows error {})", GetLastError());
			return false;
		}

		return true;
	}

	void Device::waitIdle()
	{
		if (!_queue || !_fence || !_fenceEvent)
			return;

		++_fenceValue;
		const HRESULT hr = _queue->Signal(_fence.Get(), _fenceValue);
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not signal the fence, the GPU is not waited for (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return;
		}

		waitForFence(_fenceValue);
	}

	void Device::waitForFence(std::uint64_t value)
	{
		if (_fence->GetCompletedValue() < value)
		{
			// If the event cannot be armed, it never fires: waiting on it would block forever.
			const HRESULT waited = _fence->SetEventOnCompletion(value, _fenceEvent);
			if (FAILED(waited))
			{
				LATTICE_LOG_ERROR(Renderer, "Could not wait for the fence, the GPU is not waited for (HRESULT 0x{:08X})", static_cast<unsigned long>(waited));
				return;
			}
			WaitForSingleObject(_fenceEvent, INFINITE);
		}
	}

	Device::~Device()
	{
		waitIdle();
		if (_fenceEvent)
			CloseHandle(_fenceEvent);
	}

	std::unique_ptr<Device> Device::create()
	{
		// Not std::make_unique: it cannot reach the private constructor.
		std::unique_ptr<Device> device(new Device());

		// The steps in order. The first failure stops everything: the half-built device is
		// destroyed with the unique_ptr, and the destructor copes with missing members.
		if (!device->enableDebugLayer() || !device->pickAdapter() || !device->createDevice() || !device->createQueue() || !device->createFence())
		{
			return nullptr;
		}

		return device;
	}

	rhi::Backend Device::backend() const noexcept
	{
		return rhi::Backend::D3D12;
	}

	std::string_view Device::adapterName() const noexcept
	{
		return _adapterName;
	}

	std::unique_ptr<rhi::SwapChain> Device::createSwapChain(platform::Window& window)
	{
		return SwapChain::create(*this, *_factory.Get(), *_queue.Get(), static_cast<HWND>(window.nativeHandle().hwnd), window.width(), window.height());
	}

	rhi::TextureHandle Device::addTexture(Texture texture)
	{
		return _textures.add(std::move(texture));
	}

	void Device::removeTexture(rhi::TextureHandle handle)
	{
		_textures.remove(handle);
	}

	Texture* Device::texture(rhi::TextureHandle handle)
	{
		return _textures.get(handle);
	}

	ID3D12Device& Device::nativeDevice() const noexcept
	{
		return *_device.Get();
	}

	std::unique_ptr<rhi::CommandList> Device::createCommandList()
	{
		return CommandList::create(*this);
	}

	void Device::beginFrame()
	{
		// 0 the first time round: the fence starts at 0, nothing to wait for.
		waitForFence(_frameFenceValues[_frameIndex]);
	}

	void Device::submit(rhi::CommandList& list)
	{
		// This device created list: it is a d3d12::CommandList.
		ID3D12CommandList* lists[] = { &static_cast<CommandList&>(list).native() };
		_queue->ExecuteCommandLists(1, lists);
	}

	void Device::endFrame()
	{
		++_fenceValue;
		const HRESULT hr = _queue->Signal(_fence.Get(), _fenceValue);
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not signal the end of the frame (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
		}
		_frameFenceValues[_frameIndex] = _fenceValue;
		_frameIndex = (_frameIndex + 1) % rhi::kFramesInFlight;
	}

	std::uint32_t Device::frameIndex() const noexcept
	{
		return _frameIndex;
	}
}
