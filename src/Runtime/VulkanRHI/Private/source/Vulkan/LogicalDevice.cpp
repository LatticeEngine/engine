#include "Vulkan/LogicalDevice.h"

#include <cstdint>
#include <vector>

#include "Logging/Logger.h"

namespace lattice::vulkan {
	std::unique_ptr<LogicalDevice> LogicalDevice::create(const Instance& instance, const PhysicalDevice& card)
	{
		std::unique_ptr<LogicalDevice> device(new LogicalDevice());
		device->_functions = instance.functions();

		// One queue in each family. Vulkan refuses the same family twice.
		const float priority = 1.0f;
		std::vector<VkDeviceQueueCreateInfo> queues;
		VkDeviceQueueCreateInfo queue{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
		queue.queueFamilyIndex = card.families.graphics;
		queue.queueCount = 1;
		queue.pQueuePriorities = &priority;
		queues.push_back(queue);
		if (card.families.compute != card.families.graphics)
		{
			queue.queueFamilyIndex = card.families.compute;
			queues.push_back(queue);
		}

		// What we use: Vulkan turns nothing on by itself. Those that missingFeature() checks for this card, and four
		// that every Vulkan 1.3 has. pNext links the structures, from the last one to the first.
		VkPhysicalDeviceVulkan13Features features13{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
		features13.dynamicRendering = VK_TRUE;
		features13.synchronization2 = VK_TRUE;
		features13.shaderDemoteToHelperInvocation = VK_TRUE;	// discard, as D3D12 does it
		VkPhysicalDeviceVulkan12Features features12{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
		features12.pNext = &features13;
		features12.timelineSemaphore = VK_TRUE;
		features12.scalarBlockLayout = VK_TRUE;
		features12.drawIndirectCount = VK_TRUE;

		VkPhysicalDeviceVulkan11Features features11{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES };
		features11.pNext = &features12;
		features11.shaderDrawParameters = VK_TRUE;

		VkPhysicalDeviceFeatures2 features{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
		features.pNext = &features11;
		features.features.samplerAnisotropy = VK_TRUE;
		features.features.textureCompressionBC = VK_TRUE;
		features.features.shaderClipDistance = VK_TRUE;
		features.features.multiDrawIndirect = VK_TRUE;
		features.features.drawIndirectFirstInstance = VK_TRUE;
		features.features.shaderStorageImageReadWithoutFormat = VK_TRUE;
		features.features.shaderStorageImageWriteWithoutFormat = VK_TRUE;

		// To show images in a window.
		const char* extensions[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };

		VkDeviceCreateInfo info{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
		info.pNext = &features;	// the first one: Vulkan follows the others
		info.queueCreateInfoCount = static_cast<std::uint32_t>(queues.size());
		info.pQueueCreateInfos = queues.data();
		info.enabledExtensionCount = 1;
		info.ppEnabledExtensionNames = extensions;
		const VkResult result = device->_functions.vkCreateDevice(card.handle, &info, nullptr, &device->_device);
		if (result != VK_SUCCESS)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the Vulkan device on {} (VkResult {})", card.name, static_cast<int>(result));
			return nullptr;
		}

		device->_functions.vkGetDeviceQueue(device->_device, card.families.graphics, 0, &device->_graphicsQueue);
		device->_functions.vkGetDeviceQueue(device->_device, card.families.compute, 0, &device->_computeQueue);

		return device;
	}

	LogicalDevice::~LogicalDevice()
	{
		if (_device != VK_NULL_HANDLE)
			_functions.vkDestroyDevice(_device, nullptr);
	}
}