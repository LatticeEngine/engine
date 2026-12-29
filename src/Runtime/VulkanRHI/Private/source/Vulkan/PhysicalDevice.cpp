#include "Vulkan/PhysicalDevice.h"

#include <cstdint>
#include <vector>

#include "Logging/Logger.h"

namespace lattice::vulkan {
	namespace {
		/// How much we want a card of this type: the highest wins. 0 still works: it is a driver that runs on the
		/// processor, for the machines of the CI.
		int score(VkPhysicalDeviceType type)
		{
			switch (type)
			{
			case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
				return 1;
			case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
				return 2;
			default:
				return 0;
			}
		}

		/// The first thing the engine needs and this card does not have, for the log; nullptr if it has them all.
		/// Only for a card with Vulkan 1.3: an older one does not know these structures.
		const char* missingFeature(const Functions& functions, VkPhysicalDevice device, const VkPhysicalDeviceProperties& properties)
		{
			// Each version of Vulkan added its own structure. pNext links them, and one call fills them all. A structure
			// that is not linked stays at zero: the card would look like it can do nothing of it.
			VkPhysicalDeviceVulkan12Features features12{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
			VkPhysicalDeviceVulkan11Features features11{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES };
			features11.pNext = &features12;
			VkPhysicalDeviceFeatures2 features{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
			features.pNext = &features11;
			functions.vkGetPhysicalDeviceFeatures2(device, &features);

			// Textures: seen at an angle, compressed, and used by a compute shader.
			if (!features.features.samplerAnisotropy)
				return "samplerAnisotropy";
			if (!features.features.textureCompressionBC)
				return "textureCompressionBC";
			if (!features.features.shaderStorageImageReadWithoutFormat)
				return "shaderStorageImageReadWithoutFormat";
			if (!features.features.shaderStorageImageWriteWithoutFormat)
				return "shaderStorageImageWriteWithoutFormat";

			// Shaders: SV_ClipDistance, and SV_VertexID and SV_InstanceID as in D3D12.
			if (!features.features.shaderClipDistance)
				return "shaderClipDistance";
			if (!features11.shaderDrawParameters)
				return "shaderDrawParameters";

			// Draws whose arguments, and whose number, come from a buffer.
			if (!features.features.multiDrawIndirect)
				return "multiDrawIndirect";
			if (!features.features.drawIndirectFirstInstance)
				return "drawIndirectFirstInstance";
			if (!features12.drawIndirectCount)
				return "drawIndirectCount";

			// Constant buffers: the same layout and the same largest size as in D3D12.
			if (!features12.scalarBlockLayout)
				return "scalarBlockLayout";
			if (properties.limits.maxUniformBufferRange < 64 * 1024)
				return "constant buffers of 64 KiB";

			return nullptr;
		}

		/// The first family that draws, and the first that computes without drawing: only a separate one works at the same
		/// time. Nothing if the card cannot draw, as some cards made for computing.
		std::optional<QueueFamilies> findQueueFamilies(const Functions& functions, VkPhysicalDevice device)
		{
			std::uint32_t count = 0;
			functions.vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);	// how many
			std::vector<VkQueueFamilyProperties> families(count);
			functions.vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());	// then which ones

			std::optional<std::uint32_t> graphics;
			std::optional<std::uint32_t> compute;
			for (std::uint32_t i = 0; i < count; ++i)
			{
				const bool canDraw = (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
				const bool canCompute = (families[i].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;

				if (canDraw && canCompute && !graphics.has_value())
					graphics = i;

				if (!canDraw && canCompute && !compute.has_value())
					compute = i;
			}

			if (!graphics)
				return std::nullopt;

			return QueueFamilies{ *graphics, compute.value_or(*graphics) };
		}
	}

	std::optional<PhysicalDevice> pickPhysicalDevice(const Instance& instance)
	{
		const Functions& functions = instance.functions();

		std::uint32_t count = 0;
		functions.vkEnumeratePhysicalDevices(instance.handle(), &count, nullptr);	// how many
		std::vector<VkPhysicalDevice> devices(count);
		functions.vkEnumeratePhysicalDevices(instance.handle(), &count, devices.data());	// then which ones

		std::optional<PhysicalDevice> best;
		int bestScore = -1;
		for (VkPhysicalDevice device : devices) 
		{
			VkPhysicalDeviceProperties properties{};
			functions.vkGetPhysicalDeviceProperties(device, &properties);

			// The instance can have a newer Vulkan than the driver of this card.
			if (properties.apiVersion < VK_API_VERSION_1_3) 
			{
				LATTICE_LOG_WARN(Renderer, "{} is not used: it has Vulkan {}.{}, the engine needs 1.3", properties.deviceName,
					VK_API_VERSION_MAJOR(properties.apiVersion), VK_API_VERSION_MINOR(properties.apiVersion));
				continue;
			}
			if (const char* missing = missingFeature(functions, device, properties)) 
			{
				LATTICE_LOG_WARN(Renderer, "{} is not used: it does not have {}", properties.deviceName, missing);
				continue;
			}

			const std::optional<QueueFamilies> families = findQueueFamilies(functions, device);
			if (!families)
			{
				LATTICE_LOG_WARN(Renderer, "{} is not used: it cannot draw", properties.deviceName);
				continue;
			}

			const int current = score(properties.deviceType);
			if (current > bestScore)
			{
				bestScore = current;
				best = PhysicalDevice{ device, *families, properties.deviceName };
			}
		}

		if (!best) 
		{
			LATTICE_LOG_ERROR(Renderer, "None of the {} graphics cards of this machine can run the engine with Vulkan", devices.size());
			return std::nullopt;
		}
		LATTICE_LOG_INFO(Renderer, "GPU: {} (queue families: graphics {}, compute {})", best->name, best->families.graphics, best->families.compute);
		return best;
	}
}