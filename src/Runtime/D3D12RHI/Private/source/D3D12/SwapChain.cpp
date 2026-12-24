#include "D3D12/SwapChain.h"

#include <utility>

#include "D3D12/Device.h"
#include "D3D12/Format.h"
#include "Logging/Logger.h"

namespace lattice::d3d12 {
	std::unique_ptr<SwapChain> SwapChain::create(Device& device, IDXGIFactory6& factory, ID3D12CommandQueue& queue, HWND hwnd, std::uint32_t width, std::uint32_t height)
	{
		DXGI_SWAP_CHAIN_DESC1 desc{};
		desc.Width = width;
		desc.Height = height;
		desc.Format = toDxgi(kImageFormat);
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = kBufferCount;
		desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

		Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain1;
		const HRESULT hr = factory.CreateSwapChainForHwnd(&queue, hwnd, &desc, nullptr, nullptr, &swapChain1);
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the D3D12 swap chain (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return nullptr;
		}

		std::unique_ptr<SwapChain> swapChain(new SwapChain());
		// The same object, through its version 3 interface (it can tell the current back buffer).
		const HRESULT converted = swapChain1.As(&swapChain->_swapChain);
		if (FAILED(converted))
		{
			LATTICE_LOG_ERROR(Renderer, "The swap chain does not support IDXGISwapChain3 (HRESULT 0x{:08X})", static_cast<unsigned long>(converted));
			return nullptr;
		}
		swapChain->_device = &device;
		swapChain->_width = width;
		swapChain->_height = height;

		if (!swapChain->createRtvHeap() || !swapChain->createBackBuffers())
			return nullptr;

		return swapChain;
	}

	SwapChain::~SwapChain()
	{
		releaseBackBuffers();
	}

	rhi::TextureHandle SwapChain::currentBackBuffer() const noexcept
	{
		return _backBuffers[_swapChain->GetCurrentBackBufferIndex()];
	}

	void SwapChain::present()
	{
		const HRESULT hr = _swapChain->Present(1, 0);
		if (FAILED(hr))
		{
			// Most often DXGI_ERROR_DEVICE_REMOVED: the GPU was lost (driver crash or update).
			LATTICE_LOG_ERROR(Renderer, "Present failed (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
		}
	}

	void SwapChain::resize(std::uint32_t width, std::uint32_t height)
	{
		if (width == 0 || height == 0 || (width == _width && height == _height))
		{
			return;
		}

		// ResizeBuffers fails while anyone still references an image.
		releaseBackBuffers();

		// 0 images and DXGI_FORMAT_UNKNOWN: keep the count and the format of the creation.
		const HRESULT hr = _swapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not resize the swap chain to {}x{} (HRESULT 0x{:08X})", width, height, static_cast<unsigned long>(hr));
			createBackBuffers();	// takes the old images back: the swap chain keeps working
			return;
		}

		if (!createBackBuffers()) return;

		_width = width;
		_height = height;
	}

	bool SwapChain::createRtvHeap()
	{
		D3D12_DESCRIPTOR_HEAP_DESC desc{};
		desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
		desc.NumDescriptors = kBufferCount;

		const HRESULT hr = _device->nativeDevice().CreateDescriptorHeap(&desc, IID_PPV_ARGS(&_rtvHeap));
		if (FAILED(hr))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the render target view heap (HRESULT 0x{:08X})", static_cast<unsigned long>(hr));
			return false;
		}

		_rtvSize = _device->nativeDevice().GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
		return true;
	}

	bool SwapChain::createBackBuffers()
	{
		// The view's format is not the image's: the GPU converts to sRGB what is drawn through it.
		D3D12_RENDER_TARGET_VIEW_DESC rtvDesc{};
		rtvDesc.Format = toDxgi(kFormat);
		rtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;

		D3D12_CPU_DESCRIPTOR_HANDLE rtv = _rtvHeap->GetCPUDescriptorHandleForHeapStart();
		for (UINT i = 0; i < kBufferCount; i++)
		{
			Texture texture;
			const HRESULT hr = _swapChain->GetBuffer(i, IID_PPV_ARGS(&texture.resource));
			if (FAILED(hr))
			{
				LATTICE_LOG_ERROR(Renderer, "Could not get image {} of the swap chain (HRESULT 0x{:08X})", i, static_cast<unsigned long>(hr));
				return false;
			}

			// The view first: once moved into the pool, texture is empty.
			_device->nativeDevice().CreateRenderTargetView(texture.resource.Get(), &rtvDesc, rtv);
			texture.rtv = rtv;
			texture.format = kFormat;
			_backBuffers[i] = _device->addTexture(std::move(texture));
			rtv.ptr += _rtvSize;
		}

		return true;
	}

	void SwapChain::releaseBackBuffers()
	{
		for (rhi::TextureHandle& handle : _backBuffers)
		{
			// Null if createBackBuffers stopped halfway: Pool::remove asserts on a null handle.
			if (!handle.isNull())
			{
				_device->removeTexture(handle);
			}
			handle = {};
		}
	}
}
