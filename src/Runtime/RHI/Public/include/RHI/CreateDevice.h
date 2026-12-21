#pragma once

/// @file
/// createDevice: the one place of the engine that knows the backends (ADR-0016, section 5).

#include <memory>
#include "RHI/Device.h"

namespace lattice::platform {
	class Window;
}

namespace lattice::rhi {

	/// Creates the device of backend, for the given window.
	///
	/// Backend::Auto means the default of the OS: D3D12 on Windows, Vulkan elsewhere. A backend
	/// that was not built, or that fails to start, logs an error and the default is tried instead
	/// (ADR-0016, section 4).
	///
	/// Returns nullptr only if the default backend fails as well.
	[[nodiscard]] std::unique_ptr<Device> createDevice(Backend backend, platform::Window&);
}