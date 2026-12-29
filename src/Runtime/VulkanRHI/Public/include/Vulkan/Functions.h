#pragma once

/// @file
/// The functions of Vulkan (ADR-0027, section 5). vulkan-1.dll comes with the driver of the graphics card: it is
/// loaded when the device is created, so that the engine starts without it, on another backend.

#include <vulkan/vulkan.h>

namespace lattice::vulkan {
	/// The address of each function of Vulkan the engine calls, under its own name: functions.vkCreateInstance(...).
	/// Null until it is loaded.
	struct Functions {
		/// Gives the address of all the others. The only one that vulkan-1.dll gives itself.
		PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr{ nullptr };

		// Those that need no VkInstance: loadGlobalFunctions.
		PFN_vkEnumerateInstanceVersion vkEnumerateInstanceVersion{ nullptr };
		PFN_vkEnumerateInstanceLayerProperties vkEnumerateInstanceLayerProperties{ nullptr };
		PFN_vkEnumerateInstanceExtensionProperties vkEnumerateInstanceExtensionProperties{ nullptr };
		PFN_vkCreateInstance vkCreateInstance{ nullptr };

		// Those of an instance: loadInstanceFunctions.
		PFN_vkDestroyInstance vkDestroyInstance{ nullptr };
		PFN_vkEnumeratePhysicalDevices vkEnumeratePhysicalDevices{ nullptr };
		PFN_vkGetPhysicalDeviceProperties vkGetPhysicalDeviceProperties{ nullptr };
		PFN_vkGetPhysicalDeviceFeatures2 vkGetPhysicalDeviceFeatures2{ nullptr };
		PFN_vkGetPhysicalDeviceQueueFamilyProperties vkGetPhysicalDeviceQueueFamilyProperties{ nullptr };
		PFN_vkCreateDevice vkCreateDevice{ nullptr };
		PFN_vkDestroyDevice vkDestroyDevice{ nullptr };
		PFN_vkGetDeviceQueue vkGetDeviceQueue{ nullptr };
		PFN_vkCreateWin32SurfaceKHR vkCreateWin32SurfaceKHR{ nullptr };
		PFN_vkDestroySurfaceKHR vkDestroySurfaceKHR{ nullptr };
		PFN_vkGetPhysicalDeviceSurfaceSupportKHR vkGetPhysicalDeviceSurfaceSupportKHR{ nullptr };
		PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR vkGetPhysicalDeviceSurfaceCapabilitiesKHR{ nullptr };
		PFN_vkGetPhysicalDeviceSurfaceFormatsKHR vkGetPhysicalDeviceSurfaceFormatsKHR{ nullptr };
		PFN_vkCreateSwapchainKHR vkCreateSwapchainKHR{ nullptr };
		PFN_vkDestroySwapchainKHR vkDestroySwapchainKHR{ nullptr };
		PFN_vkGetSwapchainImagesKHR vkGetSwapchainImagesKHR{ nullptr };
		PFN_vkCreateImageView vkCreateImageView{ nullptr };
		PFN_vkDestroyImageView vkDestroyImageView{ nullptr };
		PFN_vkCreateCommandPool vkCreateCommandPool{ nullptr };
		PFN_vkDestroyCommandPool vkDestroyCommandPool{ nullptr };
		PFN_vkResetCommandPool vkResetCommandPool{ nullptr };
		PFN_vkAllocateCommandBuffers vkAllocateCommandBuffers{ nullptr };
		PFN_vkBeginCommandBuffer vkBeginCommandBuffer{ nullptr };
		PFN_vkEndCommandBuffer vkEndCommandBuffer{ nullptr };
		PFN_vkCmdPipelineBarrier2 vkCmdPipelineBarrier2{ nullptr };
		PFN_vkCmdBeginRendering vkCmdBeginRendering{ nullptr };
		PFN_vkCmdEndRendering vkCmdEndRendering{ nullptr };
		PFN_vkCreateSemaphore vkCreateSemaphore{ nullptr };
		PFN_vkDestroySemaphore vkDestroySemaphore{ nullptr };
		PFN_vkDeviceWaitIdle vkDeviceWaitIdle{ nullptr };
		PFN_vkWaitSemaphores vkWaitSemaphores{ nullptr };
		PFN_vkAcquireNextImageKHR vkAcquireNextImageKHR{ nullptr };
		PFN_vkQueueSubmit2 vkQueueSubmit2{ nullptr };
		PFN_vkQueuePresentKHR vkQueuePresentKHR{ nullptr };
		PFN_vkGetSemaphoreCounterValue vkGetSemaphoreCounterValue{ nullptr };

		// The messages of the validation layer: loadDebugFunctions. Null without it.
		PFN_vkCreateDebugUtilsMessengerEXT vkCreateDebugUtilsMessengerEXT{ nullptr };
		PFN_vkDestroyDebugUtilsMessengerEXT vkDestroyDebugUtilsMessengerEXT{ nullptr };

	};

	/// Opens vulkan-1.dll and loads the functions that need no VkInstance: what is needed to create one.
	/// Logs why and returns false if this machine has no Vulkan, or one without these functions.
	[[nodiscard]] bool loadGlobalFunctions(Functions& functions);

	/// Loads the functions that need a VkInstance, once vkCreateInstance made one. After loadGlobalFunctions.
	/// Logs the name of the missing one and returns false if Vulkan does not have them all.
	[[nodiscard]] bool loadInstanceFunctions(Functions& functions, VkInstance instance);

	/// Loads the functions of the extension VK_EXT_debug_utils. Only for an instance created with it: Vulkan does not
	/// give them otherwise. Logs the name of the missing one and returns false if it does not have them all.
	[[nodiscard]] bool loadDebugFunctions(Functions& functions, VkInstance instance);
}
