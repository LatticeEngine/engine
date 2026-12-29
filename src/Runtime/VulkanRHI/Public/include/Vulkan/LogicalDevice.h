#pragma once

/// @file
/// The connection with the graphics card (ADR-0027, section 5).

#include <memory>

#include "Vulkan/Instance.h"
#include "Vulkan/PhysicalDevice.h"

namespace lattice::vulkan {
	/// A graphics card that we can give work to, as ID3D12Device: with the features the engine uses, and its queues.
	/// Vulkan calls it a logical device; the card itself is a PhysicalDevice.
	class LogicalDevice {
	public:
		/// Opens the connection with a card given by pickPhysicalDevice().
		/// Returns nullptr if the card refuses; the reason is in the log.
		[[nodiscard]] static std::unique_ptr<LogicalDevice> create(const Instance& instance, const PhysicalDevice& card);
		/// Closes it. Everything made from it must be gone, and the instance must still be there.
		~LogicalDevice();
		// Not copied: two objects would destroy the same device.
		LogicalDevice(const LogicalDevice&) = delete;
		LogicalDevice& operator=(const LogicalDevice&) = delete;

		/// What Vulkan asks for in its functions. It stays the property of this object.
		[[nodiscard]] VkDevice handle() const noexcept { return _device; }
		/// Where the work is sent. The queues belong to the device, and are not destroyed.
		[[nodiscard]] VkQueue graphicsQueue() const noexcept { return _graphicsQueue; }
		/// The same as graphicsQueue() if the card has no family apart for computing.
		[[nodiscard]] VkQueue computeQueue() const noexcept { return _computeQueue; }

	private:
		// Empty: create() fills it. The destructor also runs when create() stops halfway.
		LogicalDevice() = default;

		Functions _functions;
		VkDevice _device{ VK_NULL_HANDLE };
		VkQueue _graphicsQueue{ VK_NULL_HANDLE };
		VkQueue _computeQueue{ VK_NULL_HANDLE };
	};
}