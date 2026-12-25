#pragma once

/// @file
/// Buffer: a buffer as the D3D12 backend sees it, kept in the device's pool and found by its
/// rhi::BufferHandle (ADR-0016, section 2).

#include <cstdint>

#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/Buffer.h"

namespace lattice::d3d12 {
	/// A buffer of the D3D12 backend: its GPU memory and what a vertex or index buffer view
	/// needs. The device owns it; the engine only sees its handle.
	struct Buffer {
		Microsoft::WRL::ComPtr<ID3D12Resource> resource;	///< the GPU memory, in a default heap
		std::uint32_t size{0};								///< in bytes; a buffer view takes it in 32 bits
		rhi::BufferUsage usage{rhi::BufferUsage::Vertex};	///< what it was created for; the command list checks it
		D3D12_CPU_DESCRIPTOR_HANDLE srv{};					///< of a storage buffer: how shaders read it (t register); ptr 0 for the others
		D3D12_CPU_DESCRIPTOR_HANDLE uav{};					///< of a storage buffer: how compute shaders write it (u register); ptr 0 for the others
		std::uint32_t stride{0};							///< size of one element in bytes: one vertex, or one index (2 or 4)
	};
}
