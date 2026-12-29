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
			&& load(functions.vkGetInstanceProcAddr, instance, "vkGetSemaphoreCounterValue", functions.vkGetSemaphoreCounterValue)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkGetPhysicalDeviceMemoryProperties", functions.vkGetPhysicalDeviceMemoryProperties)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkAllocateMemory", functions.vkAllocateMemory)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkFreeMemory", functions.vkFreeMemory)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkMapMemory", functions.vkMapMemory)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreateBuffer", functions.vkCreateBuffer)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroyBuffer", functions.vkDestroyBuffer)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkGetBufferMemoryRequirements", functions.vkGetBufferMemoryRequirements)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkBindBufferMemory", functions.vkBindBufferMemory)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdCopyBuffer", functions.vkCmdCopyBuffer)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdCopyBufferToImage", functions.vkCmdCopyBufferToImage)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdCopyImageToBuffer", functions.vkCmdCopyImageToBuffer)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreateDescriptorSetLayout", functions.vkCreateDescriptorSetLayout)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroyDescriptorSetLayout", functions.vkDestroyDescriptorSetLayout)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreatePipelineLayout", functions.vkCreatePipelineLayout)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroyPipelineLayout", functions.vkDestroyPipelineLayout)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreateShaderModule", functions.vkCreateShaderModule)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroyShaderModule", functions.vkDestroyShaderModule)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreateGraphicsPipelines", functions.vkCreateGraphicsPipelines)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreateComputePipelines", functions.vkCreateComputePipelines)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroyPipeline", functions.vkDestroyPipeline)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdBindPipeline", functions.vkCmdBindPipeline)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdSetViewport", functions.vkCmdSetViewport)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdSetScissor", functions.vkCmdSetScissor)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdDraw", functions.vkCmdDraw)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdBindVertexBuffers", functions.vkCmdBindVertexBuffers)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdBindIndexBuffer", functions.vkCmdBindIndexBuffer)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdDrawIndexed", functions.vkCmdDrawIndexed)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdDrawIndexedIndirect", functions.vkCmdDrawIndexedIndirect)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdDrawIndexedIndirectCount", functions.vkCmdDrawIndexedIndirectCount)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdDispatch", functions.vkCmdDispatch)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdDispatchIndirect", functions.vkCmdDispatchIndirect)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreateDescriptorPool", functions.vkCreateDescriptorPool)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroyDescriptorPool", functions.vkDestroyDescriptorPool)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkResetDescriptorPool", functions.vkResetDescriptorPool)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkAllocateDescriptorSets", functions.vkAllocateDescriptorSets)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkUpdateDescriptorSets", functions.vkUpdateDescriptorSets)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCmdBindDescriptorSets", functions.vkCmdBindDescriptorSets)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreateImage", functions.vkCreateImage)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkCreateSampler", functions.vkCreateSampler)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroySampler", functions.vkDestroySampler)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroyImage", functions.vkDestroyImage)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkGetImageMemoryRequirements", functions.vkGetImageMemoryRequirements)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkBindImageMemory", functions.vkBindImageMemory);
	}

	bool loadDebugFunctions(Functions& functions, VkInstance instance)
	{
		return load(functions.vkGetInstanceProcAddr, instance, "vkCreateDebugUtilsMessengerEXT", functions.vkCreateDebugUtilsMessengerEXT)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkDestroyDebugUtilsMessengerEXT", functions.vkDestroyDebugUtilsMessengerEXT)
			&& load(functions.vkGetInstanceProcAddr, instance, "vkSetDebugUtilsObjectNameEXT", functions.vkSetDebugUtilsObjectNameEXT);
	}
}