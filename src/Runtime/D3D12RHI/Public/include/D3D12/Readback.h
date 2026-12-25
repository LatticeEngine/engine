#pragma once

/// @file
/// Readback: a copy of a texture or of a buffer on its way to the CPU, kept in the device's pool and found by its
/// rhi::ReadbackHandle (ADR-0020, section 5).

#include <cstdint>

#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/Format.h"

namespace lattice::d3d12 {
	/// The buffer the GPU copies the pixels into, and what is needed to read them there. The bytes of a
	/// buffer are one row, of format Unknown.
	struct Readback {
		Microsoft::WRL::ComPtr<ID3D12Resource> resource;	///< a buffer in a readback heap: the GPU writes it, the CPU reads it
		rhi::Format format{ rhi::Format::Unknown };			///< of one pixel
		std::uint32_t width{ 0 };							///< in pixels
		std::uint32_t height{ 0 };							///< in pixels
		std::uint32_t rowPitch{ 0 };						///< bytes from one row to the next in the buffer: D3D12 pads them to 256
		std::uint64_t fenceValue{ 0 };						///< the copy is done once the fence reaches it; 0: its command list is not submitted yet
		bool destroyed{ false };							///< destroy() was called: only waits to be released
	};
}
