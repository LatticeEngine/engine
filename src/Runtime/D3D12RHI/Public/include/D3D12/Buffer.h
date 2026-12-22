#pragma once

/// @file
/// Buffer: a buffer as the D3D12 backend sees it, kept in the device's pool and found by its
/// rhi::BufferHandle (ADR-0016, section 2).

#include <cstdint>

#include <d3d12.h>
#include <wrl/client.h>

namespace lattice::d3d12 {
	/// A buffer of the D3D12 backend: its GPU memory and what a vertex buffer view needs. The device
	/// owns it; the engine only sees its handle.
	struct Buffer {
		Microsoft::WRL::ComPtr<ID3D12Resource> resource;	///< the GPU memory, in an upload heap for now
		std::uint32_t size{0};								///< in bytes; a vertex buffer view takes it in 32 bits
		std::uint32_t stride{0};							///< size of one element in bytes: one vertex
	};
}
