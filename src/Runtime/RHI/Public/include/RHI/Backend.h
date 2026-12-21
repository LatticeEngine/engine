#pragma once

#include <cstdint>

namespace lattice::rhi {
	enum class Backend : std::uint8_t
	{
		Auto = 0,
		D3D12 = 1,
		Vulkan = 2,
		OpenGL = 3
	}; 
}