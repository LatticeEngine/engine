#pragma once

/// @file
/// The Direct3D 12 swap chain, private to the D3D12 backend (ADR-0016, step 3).

#include <memory>
#include <cstdint>
#include <array>

#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include "RHI/Format.h"
#include "RHI/Handle.h"
#include "RHI/SwapChain.h"

namespace lattice::d3d12 {
	class Device;

	/// The swap chain of the D3D12 backend: a DXGI flip-model swap chain of kBufferCount images,
	/// tied to the graphics queue that draws into it. Created by d3d12::Device::createSwapChain().
	///
	/// Its images are textures of the device's pool, found by their handle: the device must outlive
	/// the swap chain.
	class SwapChain final : public rhi::SwapChain {
	public:
		/// Creates the swap chain of the window hwnd, with images of width x height pixels, and a
		/// render target view for each image. factory and queue are the device's; the swap chain
		/// keeps device (its images go in its pool), not the others. nullptr on failure; the reason
		/// is in the log.
		[[nodiscard]] static std::unique_ptr<SwapChain> create(Device& device, IDXGIFactory6& factory, ID3D12CommandQueue& queue, HWND hwnd, std::uint32_t width, std::uint32_t height);
		/// Gives the images back to the device's pool. The GPU must no longer use them.
		~SwapChain() override;

		void present() override;
		void resize(std::uint32_t width, std::uint32_t height) override;
		[[nodiscard]] std::uint32_t width() const noexcept override { return _width; }
		[[nodiscard]] std::uint32_t height() const noexcept override { return _height; }
		/// Always kFormat.
		[[nodiscard]] rhi::Format format() const noexcept override { return kFormat; }
		/// The handle of the image DXGI gives to draw into this frame.
		[[nodiscard]] rhi::TextureHandle currentBackBuffer() const noexcept override;

	private:
		SwapChain() = default;
		// Creates _rtvHeap, kBufferCount render target views, and reads _rtvSize. Once, in create().
		bool createRtvHeap();
		// Gets the images from _swapChain, writes a view of each in _rtvHeap, and adds them to the
		// device's pool: their handles go in _backBuffers. In create(), and again in resize() after
		// ResizeBuffers.
		bool createBackBuffers();
		// Removes the images from the device's pool and nulls their handles. In the destructor, and
		// in resize() before ResizeBuffers (it needs every reference to the images released).
		void releaseBackBuffers();

		/// One image on screen, one being drawn: the two frames in flight (ADR-0016, section 3).
		static constexpr UINT kBufferCount = 2;
		/// The format of the views, hence of what is drawn: linear colours, written as sRGB, which
		/// displays expect (ADR-0020, section 4).
		static constexpr rhi::Format kFormat = rhi::Format::RGBA8UnormSrgb;
		/// The format of the images themselves: the same bytes. A flip-model swap chain refuses an
		/// sRGB one.
		static constexpr rhi::Format kImageFormat = rhi::Format::RGBA8Unorm;

		Device* _device{ nullptr };								// owns the images; outlives the swap chain
		// IDXGISwapChain3: the version that tells which image is the current back buffer.
		Microsoft::WRL::ComPtr<IDXGISwapChain3> _swapChain;
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> _rtvHeap;	// one render target view per image
		UINT _rtvSize{ 0 };										// bytes between two views in _rtvHeap
		std::uint32_t _width{ 0 };
		std::uint32_t _height{ 0 };
		std::array<rhi::TextureHandle, kBufferCount> _backBuffers;	// in the device's pool
	};
}
