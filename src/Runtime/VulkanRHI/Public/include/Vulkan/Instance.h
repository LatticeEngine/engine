#pragma once

/// @file
/// The Vulkan instance: the connection between the program and Vulkan (ADR-0027, section 5).

#include <memory>

#include "Vulkan/Functions.h"

namespace lattice::vulkan {
	/// Says to Vulkan who we are and what we need, and owns what it gives back. The graphics cards are listed from
	/// it, as from the DXGI factory in Direct3D. It is made first and destroyed last: everything else comes from it.
	class Instance {
	public:
		/// Loads Vulkan, then creates an instance that can draw in a window.
		/// In Debug, with the Vulkan SDK, the validation layer checks every call: its messages are in the log.
		/// Returns nullptr if this machine has no Vulkan 1.3; the reason is in the log.
		[[nodiscard]] static std::unique_ptr<Instance> create();
		/// Destroys the instance. Everything made from it must be gone.
		~Instance();
		// Not copied: two objects would destroy the same instance.
		Instance(const Instance&) = delete;
		Instance& operator=(const Instance&) = delete;

		/// What Vulkan asks for in its functions. It stays the property of this object.
		[[nodiscard]] VkInstance handle() const noexcept { return _instance; }
		/// The functions of Vulkan, those of the instance included.
		[[nodiscard]] const Functions& functions() const noexcept { return _functions; }

	private:
		// Empty: create() fills it. The destructor also runs when create() stops halfway.
		Instance() = default;

		Functions _functions;
		VkInstance _instance{ VK_NULL_HANDLE };
		VkDebugUtilsMessengerEXT _messenger{ VK_NULL_HANDLE };	// sends the validation messages to the log; null without the layer
	};
}