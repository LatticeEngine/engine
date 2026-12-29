#pragma once

/// @file
/// The link between a window and Vulkan (ADR-0027, section 5).

#include <memory>

#include "Vulkan/Instance.h"
#include "Vulkan/PhysicalDevice.h"

namespace lattice::vulkan {
	/// A window, as Vulkan sees it. Vulkan also runs on systems that are not Windows and does not know what an HWND is:
	/// only this class does, and the swap chain is made from the surface.
	class Surface {
	public:
		/// Makes the surface of a window, and checks that the graphics queue of the card can show images there.
		/// Returns nullptr if it cannot; the reason is in the log.
		[[nodiscard]] static std::unique_ptr<Surface> create(const Instance& instance, const PhysicalDevice& card, HWND window);
		/// Destroys it. The swap chain must be gone; the window and the instance must still be there.
		~Surface();
		// Not copied: two objects would destroy the same surface.
		Surface(const Surface&) = delete;
		Surface& operator=(const Surface&) = delete;

		/// What Vulkan asks for in its functions. It stays the property of this object.
		[[nodiscard]] VkSurfaceKHR handle() const noexcept { return _surface; }

	private:
		// Empty: create() fills it. The destructor also runs when create() stops halfway.
		Surface() = default;

		Functions _functions;
		VkInstance _instance{ VK_NULL_HANDLE };	// not ours: the surface is destroyed with it
		VkSurfaceKHR _surface{ VK_NULL_HANDLE };
	};
}