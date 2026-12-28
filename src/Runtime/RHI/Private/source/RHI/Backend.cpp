#include "RHI/Backend.h"

#include <cstring>

namespace lattice::rhi {
	std::optional<Backend> parseBackend(std::span<const char* const> arguments)
	{
		std::optional<Backend> value = std::nullopt;

		for (std::size_t i = 0; i < arguments.size(); i++)
		{
			if (strcmp(arguments[i], "-d3d12") == 0)
				value = Backend::D3D12;

			if (strcmp(arguments[i], "-vulkan") == 0)
				value = Backend::Vulkan;

			if (strcmp(arguments[i], "-opengl") == 0)
				value = Backend::OpenGL;
		}

		return value;
	}
}