#pragma once

/// @file
/// SwapChain: the images a window shows, drawn one while the other is on screen (ADR-0016, step 3).

#include <cstdint>

#include "RHI/Handle.h"
#include "RHI/Format.h"

namespace lattice::rhi {
	/// The images of a window: the GPU draws into the back buffer while the screen shows the front
	/// one, then present() swaps them. Created by Device::createSwapChain() for one window; each
	/// backend derives from it.
	///
	/// It owns the window's images, so it cannot be copied. Only a backend can construct one.
	class SwapChain {
	public:
		/// Releases the images. Virtual: a backend's swap chain is destroyed through a SwapChain.
		virtual ~SwapChain() = default;

		SwapChain(const SwapChain&) = delete;
		SwapChain& operator=(const SwapChain&) = delete;

		/// Shows the back buffer that was just drawn, at the next refresh of the screen (vsync).
		virtual void present() = 0;
		/// Recreates the images at the new size of the window. The GPU must no longer use them.
		virtual void resize(std::uint32_t width, std::uint32_t height) = 0;
		/// Width of the images, in pixels.
		[[nodiscard]] virtual std::uint32_t width() const noexcept = 0;
		/// Height of the images, in pixels.
		[[nodiscard]] virtual std::uint32_t height() const noexcept = 0;
		/// The format of the images' pixels: the renderTargetFormat of a pipeline that draws into
		/// them. It does not change with resize().
		[[nodiscard]] virtual Format format() const noexcept = 0;
		/// The image to draw into this frame. It changes after each present(): the images take
		/// turns. Valid until the next resize() or the destruction of the swap chain.
		[[nodiscard]] virtual TextureHandle currentBackBuffer() const noexcept = 0;

	protected:
		/// Only backends construct a swap chain.
		SwapChain() = default;
	};
}
