#include "Vulkan/Functions.h"

#include "Logging/Logger.h"

namespace lattice::vulkan {
	namespace {
		/// Asks Vulkan for the address of one function, and writes it in the table. Logs an error with its name and
		/// returns false if Vulkan does not have it. Nothing checks that name is the function of this pointer.
		template <typename Function>
		bool load(PFN_vkGetInstanceProcAddr getAddress, VkInstance instance, const char* name, Function& function)
		{
			function = reinterpret_cast<Function>(getAddress(instance, name));
			if (function == nullptr) 
			{
				LATTICE_LOG_ERROR(Renderer, "Vulkan has no function {}", name);
				return false;
			}
			return true;
		}
	}

	bool loadGlobalFunctions(Functions& functions)
	{
		// Only the folder of Windows: a vulkan-1.dll left next to the program is not the one of the driver.
		// Never closed: the table points into it until the end of the program.
		const HMODULE library = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		if (library == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "vulkan-1.dll was not found: the driver of the graphics card does not support Vulkan");
			return false;
		}

		functions.vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(library, "vkGetInstanceProcAddr"));
		if (functions.vkGetInstanceProcAddr == nullptr)
		{
			LATTICE_LOG_ERROR(Renderer, "vulkan-1.dll has no vkGetInstanceProcAddr: it is not the one of Vulkan");
			return false;
		}

		return load(functions.vkGetInstanceProcAddr, VK_NULL_HANDLE, "vkEnumerateInstanceVersion", functions.vkEnumerateInstanceVersion)
			&& load(functions.vkGetInstanceProcAddr, VK_NULL_HANDLE, "vkEnumerateInstanceLayerProperties", functions.vkEnumerateInstanceLayerProperties)
			&& load(functions.vkGetInstanceProcAddr, VK_NULL_HANDLE, "vkEnumerateInstanceExtensionProperties", functions.vkEnumerateInstanceExtensionProperties)
			&& load(functions.vkGetInstanceProcAddr, VK_NULL_HANDLE, "vkCreateInstance", functions.vkCreateInstance);
	}

	bool loadInstanceFunctions(Functions& functions, VkInstance instance)
	{
		return load(functions.vkGetInstanceProcAddr, instance, "vkDestroyInstance", functions.vkDestroyInstance)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkEnumeratePhysicalDevices", functions.vkEnumeratePhysicalDevices)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkGetPhysicalDeviceProperties", functions.vkGetPhysicalDeviceProperties)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkGetPhysicalDeviceFeatures2", functions.vkGetPhysicalDeviceFeatures2)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkGetPhysicalDeviceQueueFamilyProperties", functions.vkGetPhysicalDeviceQueueFamilyProperties)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreateDevice", functions.vkCreateDevice)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroyDevice", functions.vkDestroyDevice)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkGetDeviceQueue", functions.vkGetDeviceQueue)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreateWin32SurfaceKHR", functions.vkCreateWin32SurfaceKHR)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroySurfaceKHR", functions.vkDestroySurfaceKHR)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkGetPhysicalDeviceSurfaceSupportKHR", functions.vkGetPhysicalDeviceSurfaceSupportKHR)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR", functions.vkGetPhysicalDeviceSurfaceCapabilitiesKHR)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkGetPhysicalDeviceSurfaceFormatsKHR", functions.vkGetPhysicalDeviceSurfaceFormatsKHR)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreateSwapchainKHR", functions.vkCreateSwapchainKHR)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroySwapchainKHR", functions.vkDestroySwapchainKHR)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkGetSwapchainImagesKHR", functions.vkGetSwapchainImagesKHR)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreateImageView", functions.vkCreateImageView)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroyImageView", functions.vkDestroyImageView)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreateCommandPool", functions.vkCreateCommandPool)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroyCommandPool", functions.vkDestroyCommandPool)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkResetCommandPool", functions.vkResetCommandPool)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkAllocateCommandBuffers", functions.vkAllocateCommandBuffers)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkBeginCommandBuffer", functions.vkBeginCommandBuffer)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkEndCommandBuffer", functions.vkEndCommandBuffer)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdPipelineBarrier2", functions.vkCmdPipelineBarrier2)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdBeginRendering", functions.vkCmdBeginRendering)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdEndRendering", functions.vkCmdEndRendering)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreateSemaphore", functions.vkCreateSemaphore)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroySemaphore", functions.vkDestroySemaphore)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDeviceWaitIdle", functions.vkDeviceWaitIdle)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkWaitSemaphores", functions.vkWaitSemaphores)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkAcquireNextImageKHR", functions.vkAcquireNextImageKHR)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkQueueSubmit2", functions.vkQueueSubmit2)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkQueuePresentKHR", functions.vkQueuePresentKHR)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkGetSemaphoreCounterValue", functions.vkGetSemaphoreCounterValue);
	}

	bool loadDebugFunctions(Functions& functions, VkInstance instance)
	{
		return load(functions.vkGetInstanceProcAddr, instance, "vkCreateDebugUtilsMessengerEXT", functions.vkCreateDebugUtilsMessengerEXT)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroyDebugUtilsMessengerEXT", functions.vkDestroyDebugUtilsMessengerEXT);
	}
}