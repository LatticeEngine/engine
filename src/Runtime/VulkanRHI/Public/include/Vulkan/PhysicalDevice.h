#pragma once

/// @file
/// The choice of the graphics card for the Vulkan backend (ADR-0027, section 5).

#include <cstdint>
#include <optional>
#include <string>

#include "Vulkan/Instance.h"

namespace lattice::vulkan {
	/// The queues of a card come in families, which do not all accept the same work. Vulkan names a family by its number:
	/// here, the one for each rhi::QueueType.
	struct QueueFamilies {
		std::uint32_t graphics{ 0 };	///< accepts everything
		std::uint32_t compute{ 0 };		///< works while the other one draws; the same as graphics if the card has no such family
	};

	/// A graphics card, as Vulkan lists it. It is found, not created: there is nothing to destroy, and it lives as
	/// long as the instance.
	struct PhysicalDevice {
		VkPhysicalDevice handle{ VK_NULL_HANDLE };
		QueueFamilies families;
		std::string name;	///< for the log and the tests example: "NVIDIA GeForce GTX 1060 3GB"
	};

	/// The best card with Vulkan 1.3 and all that the engine needs (ADR-0027, section 5): a real graphics card before
	/// the one inside the processor, then what is left, such as a driver that runs on the processor. Vulkan gives them in no useful order.
	/// Logs why each other card is refused, then an error and returns nothing if none is left.
	[[nodiscard]] std::optional<PhysicalDevice> pickPhysicalDevice(const Instance& instance);
}