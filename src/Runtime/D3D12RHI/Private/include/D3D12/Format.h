#pragma once

/// @file
/// The RHI's formats as Direct3D 12 names them. Private: only the backend's sources convert.

#include <dxgiformat.h>

#include "RHI/Format.h"

namespace lattice::d3d12 {
	/// The DXGI_FORMAT of an rhi::Format. inline: defined in a header that several .cpp files
	/// include, it must not be one definition per file.
	[[nodiscard]] inline DXGI_FORMAT toDxgi(rhi::Format format) noexcept
	{
		switch (format) {
		case rhi::Format::Unknown:     return DXGI_FORMAT_UNKNOWN;
		case rhi::Format::RGBA8Unorm:  return DXGI_FORMAT_R8G8B8A8_UNORM;
		case rhi::Format::RG32Float:   return DXGI_FORMAT_R32G32_FLOAT;
		case rhi::Format::RGB32Float:  return DXGI_FORMAT_R32G32B32_FLOAT;
		case rhi::Format::RGBA32Float: return DXGI_FORMAT_R32G32B32A32_FLOAT;
		case rhi::Format::D32Float:    return DXGI_FORMAT_D32_FLOAT;
		case rhi::Format::RGBA8UnormSrgb: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
		case rhi::Format::RGBA16Float: return DXGI_FORMAT_R16G16B16A16_FLOAT;
		case rhi::Format::R32Float:    return DXGI_FORMAT_R32_FLOAT;
		case rhi::Format::R32Uint:     return DXGI_FORMAT_R32_UINT;
		case rhi::Format::RG16Float:   return DXGI_FORMAT_R16G16_FLOAT;
		case rhi::Format::BC5Unorm:    return DXGI_FORMAT_BC5_UNORM;
		case rhi::Format::BC7Unorm:    return DXGI_FORMAT_BC7_UNORM;
		case rhi::Format::BC7UnormSrgb: return DXGI_FORMAT_BC7_UNORM_SRGB;
		case rhi::Format::BGRA8UnormSrgb: return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
		case rhi::Format::R8Unorm:     return DXGI_FORMAT_R8_UNORM;
		}
		return DXGI_FORMAT_UNKNOWN;
	}
}
