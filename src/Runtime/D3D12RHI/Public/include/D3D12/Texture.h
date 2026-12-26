#pragma once

/// @file
/// Texture: a texture as the D3D12 backend sees it, kept in the device's pool and found by its
/// rhi::TextureHandle (ADR-0016, section 2).

#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/Format.h"

namespace lattice::d3d12 {
	/// A texture of the D3D12 backend: its GPU memory and, when it can be drawn into, the address of
	/// its view as a render target or as a depth target, and when shaders can read it, of the view they
	/// read it through. The device owns it; the engine only sees its handle.
	struct Texture {
		Microsoft::WRL::ComPtr<ID3D12Resource> resource;	///< the GPU memory
		D3D12_CPU_DESCRIPTOR_HANDLE rtv{};					///< its view as a render target; ptr 0 if none
		D3D12_CPU_DESCRIPTOR_HANDLE dsv{};					///< its view as a depth target; ptr 0 if none
		D3D12_CPU_DESCRIPTOR_HANDLE srv{};					///< its view for shaders, in DescriptorHeaps; ptr 0 if none. With one and neither rtv nor uavs, it stays in the state shaders need, outside a copy
		std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> uavs;		///< of a storage texture: its views for compute shaders to write it, one per level, in DescriptorHeaps
		rhi::Format format{ rhi::Format::Unknown };			///< the one asked for, that a pipeline must match, or the one of the swap chain for its images
		bool isCube{ false };								///< six faces, read as a TextureCube: a pipeline that expects a flat texture cannot use it
		bool ownedByDevice{ false };						///< created by Device::createTexture; false for an image of the swap chain, which Device::destroy refuses
	};
}
