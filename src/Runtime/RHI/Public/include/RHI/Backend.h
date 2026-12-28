#pragma once

/// @file
/// Backend: the graphics APIs the engine can run on, and how the command line picks one (ADR-0016,
/// section 4).

#include <cstdint>
#include <optional>
#include <span>

namespace lattice::rhi {
	/// A graphics API. createDevice falls back to the default one if it was not built or does not start.
	enum class Backend : std::uint8_t
	{
		Auto = 0,	///< the default of the OS: D3D12 on Windows, Vulkan elsewhere
		D3D12 = 1,
		Vulkan = 2,
		OpenGL = 3
	}; 

	/// The backend the command line asks for: -d3d12, -vulkan or -opengl. The last one wins, so an option added
	/// at the end of a shortcut replaces the one before. The other arguments are ignored: they may be for
	/// another part of the engine.
	/// @param arguments Those of main(). The path of the program, the first, can stay.
	/// @return Nothing if no argument names a backend: the choice made in the code stays, which Backend::Auto
	/// would replace.
	[[nodiscard]] std::optional<Backend> parseBackend(std::span<const char* const> arguments);
}
