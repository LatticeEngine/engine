#include "RHI/CreateDevice.h"

#include <string_view>

#include "Logging/Logger.h"
#include "Platform/Window.h"

#ifdef LATTICE_RHI_D3D12
#include "D3D12/Device.h"
#endif
#ifdef LATTICE_RHI_VULKAN
#include "Vulkan/Device.h"
#endif

namespace lattice::rhi {
	namespace {
		/// The backend used for Backend::Auto, and when the requested one fails (ADR-0016, section 4).
		constexpr Backend defaultBackend()
		{
#ifdef _WIN32
			return Backend::D3D12;
#else
			return Backend::Vulkan;
#endif
		}

		/// The name of a backend, for the log.
		std::string_view backendName(Backend backend)
		{
			switch (backend) {
			case Backend::Auto:   return "Auto";
			case Backend::D3D12:  return "D3D12";
			case Backend::Vulkan: return "Vulkan";
			case Backend::OpenGL: return "OpenGL";
			}
			return "Unknown";
		}

		/// Tries to create the device of one backend, with no fallback. nullptr if it was not built
		/// or fails to start.
		std::unique_ptr<Device> tryCreate(Backend backend, [[maybe_unused]] platform::Window& window)
		{
			switch (backend) {
				// The window is for the swap chain: neither D3D12 nor Vulkan needs it to create the device.
#ifdef LATTICE_RHI_D3D12
			case Backend::D3D12:
				return d3d12::Device::create();
#else
			case Backend::D3D12:
#endif
#ifdef LATTICE_RHI_VULKAN
			case Backend::Vulkan:
				return vulkan::Device::create();
#else
			case Backend::Vulkan:
#endif
			case Backend::OpenGL:
				// Backends without a module yet, or not built on this OS (ADR-0016, section 4).
				LATTICE_LOG_ERROR(Renderer, "The {} backend was not built", backendName(backend));
				return nullptr;
			case Backend::Auto:
				// createDevice() resolves Auto before calling tryCreate().
				return nullptr;
			}
			return nullptr;
		}
	}

	std::unique_ptr<Device> createDevice(Backend backend, platform::Window& window)
	{
		if (backend == Backend::Auto) {
			backend = defaultBackend();
		}

		std::unique_ptr<Device> device = tryCreate(backend, window);
		if (device == nullptr && backend != defaultBackend()) {
			LATTICE_LOG_ERROR(Renderer, "The {} backend failed, falling back to {}",
				backendName(backend), backendName(defaultBackend()));
			device = tryCreate(defaultBackend(), window);
		}

		if (device == nullptr) {
			LATTICE_LOG_ERROR(Renderer, "No graphics device could be created");
		}
		return device;
	}
}
