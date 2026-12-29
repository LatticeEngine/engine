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
		PFN_vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties{ nullptr };
		PFN_vkAllocateMemory vkAllocateMemory{ nullptr };
		PFN_vkFreeMemory vkFreeMemory{ nullptr };
		PFN_vkMapMemory vkMapMemory{ nullptr };
		PFN_vkCreateBuffer vkCreateBuffer{ nullptr };
		PFN_vkDestroyBuffer vkDestroyBuffer{ nullptr };
		PFN_vkGetBufferMemoryRequirements vkGetBufferMemoryRequirements{ nullptr };
		PFN_vkBindBufferMemory vkBindBufferMemory{ nullptr };
		PFN_vkCmdCopyBuffer vkCmdCopyBuffer{ nullptr };
		PFN_vkCmdCopyBufferToImage vkCmdCopyBufferToImage{ nullptr };
		PFN_vkCmdCopyImageToBuffer vkCmdCopyImageToBuffer{ nullptr };
		PFN_vkCreateDescriptorSetLayout vkCreateDescriptorSetLayout{ nullptr };
		PFN_vkDestroyDescriptorSetLayout vkDestroyDescriptorSetLayout{ nullptr };
		PFN_vkCreatePipelineLayout vkCreatePipelineLayout{ nullptr };
		PFN_vkDestroyPipelineLayout vkDestroyPipelineLayout{ nullptr };
		PFN_vkCreateShaderModule vkCreateShaderModule{ nullptr };
		PFN_vkDestroyShaderModule vkDestroyShaderModule{ nullptr };
		PFN_vkCreateGraphicsPipelines vkCreateGraphicsPipelines{ nullptr };
		PFN_vkCreateComputePipelines vkCreateComputePipelines{ nullptr };
		PFN_vkDestroyPipeline vkDestroyPipeline{ nullptr };
		PFN_vkCmdBindPipeline vkCmdBindPipeline{ nullptr };
		PFN_vkCmdSetViewport vkCmdSetViewport{ nullptr };
		PFN_vkCmdSetScissor vkCmdSetScissor{ nullptr };
		PFN_vkCmdDraw vkCmdDraw{ nullptr };
		PFN_vkCmdBindVertexBuffers vkCmdBindVertexBuffers{ nullptr };
		PFN_vkCmdBindIndexBuffer vkCmdBindIndexBuffer{ nullptr };
		PFN_vkCmdDrawIndexed vkCmdDrawIndexed{ nullptr };
		PFN_vkCmdDrawIndexedIndirect vkCmdDrawIndexedIndirect{ nullptr };
		PFN_vkCmdDrawIndexedIndirectCount vkCmdDrawIndexedIndirectCount{ nullptr };
		PFN_vkCmdDispatch vkCmdDispatch{ nullptr };
		PFN_vkCmdDispatchIndirect vkCmdDispatchIndirect{ nullptr };
		PFN_vkCreateDescriptorPool vkCreateDescriptorPool{ nullptr };
		PFN_vkDestroyDescriptorPool vkDestroyDescriptorPool{ nullptr };
		PFN_vkResetDescriptorPool vkResetDescriptorPool{ nullptr };
		PFN_vkAllocateDescriptorSets vkAllocateDescriptorSets{ nullptr };
		PFN_vkUpdateDescriptorSets vkUpdateDescriptorSets{ nullptr };
		PFN_vkCmdBindDescriptorSets vkCmdBindDescriptorSets{ nullptr };
		PFN_vkCreateImage vkCreateImage{ nullptr };
		PFN_vkCreateSampler vkCreateSampler{ nullptr };
		PFN_vkDestroySampler vkDestroySampler{ nullptr };
		PFN_vkDestroyImage vkDestroyImage{ nullptr };
		PFN_vkGetImageMemoryRequirements vkGetImageMemoryRequirements{ nullptr };
		PFN_vkBindImageMemory vkBindImageMemory{ nullptr };

		// The messages of the validation layer, and the names it shows: loadDebugFunctions. Null without it.
		PFN_vkCreateDebugUtilsMessengerEXT vkCreateDebugUtilsMessengerEXT{ nullptr };
		PFN_vkDestroyDebugUtilsMessengerEXT vkDestroyDebugUtilsMessengerEXT{ nullptr };
		PFN_vkSetDebugUtilsObjectNameEXT vkSetDebugUtilsObjectNameEXT{ nullptr };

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
