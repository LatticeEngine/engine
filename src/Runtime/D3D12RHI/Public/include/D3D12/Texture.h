#pragma once

/// @file
/// Texture: a texture as the D3D12 backend sees it, kept in the device's pool and found by its
/// rhi::TextureHandle (ADR-0016, section 2).

#include <d3d12.h>
#include <wrl/client.h>

namespace lattice::d3d12 {
	/// A texture of the D3D12 backend: its GPU memory and, when it can be drawn into, the address of
	/// its render target view. The device owns it; the engine only sees its handle.
	struct Texture {
		Microsoft::WRL::ComPtr<ID3D12Resource> resource;	///< the GPU memory
		D3D12_CPU_DESCRIPTOR_HANDLE rtv{};					///< its view as a render target; ptr 0 if none
	};
}
