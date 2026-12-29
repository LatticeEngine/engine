#include "Vulkan/Instance.h"

#include <cstring>
#include <vector>

#include "Logging/Logger.h"

namespace lattice::vulkan {
	namespace {
		/// Whether this machine has a layer: Vulkan refuses to make an instance with one it does not know.
		bool hasLayer(const Functions& functions, const char* name)
		{
			std::uint32_t count = 0;
			functions.vkEnumerateInstanceLayerProperties(&count, nullptr);	// how many
			std::vector<VkLayerProperties> layers(count);
			functions.vkEnumerateInstanceLayerProperties(&count, layers.data());	// then which ones

			for (const VkLayerProperties& layer : layers)
			{
				if (strcmp(name, layer.layerName) == 0)
					return true;
			}

			return false;
		}

		/// The validation layer calls this for each of its messages. Vulkan chose the parameters; the two without a name
		/// are the family of the message and a pointer of our choice, which we do not use.
		VKAPI_ATTR VkBool32 VKAPI_CALL onMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void*)
		{
			if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
				LATTICE_LOG_ERROR(Renderer, "Vulkan: {}", data->pMessage);
			}
			else {
				LATTICE_LOG_WARN(Renderer, "Vulkan: {}", data->pMessage);
			}
			// The call goes on. VK_TRUE would make it fail, which is only for testing the layers.
			return VK_FALSE;
		}
	}

	std::unique_ptr<Instance> Instance::create()
	{
		std::unique_ptr<Instance> instance(new Instance());
		if (!loadGlobalFunctions(instance->_functions)) {
			return nullptr;	// it logged why
		}

		std::uint32_t version = 0;
		VkResult r = instance->_functions.vkEnumerateInstanceVersion(&version);
		if (r != VK_SUCCESS) {
			LATTICE_LOG_ERROR(Renderer, "Vulkan did not give its version (VkResult {})", static_cast<int>(r));
			return nullptr;
		}

		if (version < VK_API_VERSION_1_3)
		{
			LATTICE_LOG_ERROR(Renderer, "This machine has Vulkan {}.{}, the engine needs 1.3: update the driver of the graphics card",
				VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version));
			return nullptr;
		}

		// Who we are.
		VkApplicationInfo application{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
		application.pEngineName = "Lattice";
		application.apiVersion = VK_API_VERSION_1_3;

		// Vulkan can also run without a screen: drawing in a window is an extension, and so is a window of Windows.
		std::vector<const char*> extensions = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME };

		// What we ask for.
		VkInstanceCreateInfo info{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
		info.pApplicationInfo = &application;

#ifndef NDEBUG
		// Checks each of our calls, and says what is wrong. It comes with the Vulkan SDK: a player does not have it.
		const char* validation = "VK_LAYER_KHRONOS_validation";
		if (hasLayer(instance->_functions, validation)) {
			info.enabledLayerCount = 1;
			info.ppEnabledLayerNames = &validation;
			// To receive its messages. The layer brings this extension: without it, it may not exist.
			extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
			LATTICE_LOG_INFO(Renderer, "Vulkan validation layer enabled");
		}
		else {
			LATTICE_LOG_WARN(Renderer, "Vulkan validation layer unavailable: install the Vulkan SDK to get its messages");
		}
#endif
		// Once the list is complete: a vector that grows can move.
		info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
		info.ppEnabledExtensionNames = extensions.data();

		const VkResult result = instance->_functions.vkCreateInstance(&info, nullptr, &instance->_instance);
		if (result != VK_SUCCESS)	
		{ 
			LATTICE_LOG_ERROR(Renderer, "Could not create the Vulkan instance (VkResult {})", static_cast<int>(result));
			return nullptr;
		}

		if (!loadInstanceFunctions(instance->_functions, instance->_instance)) 
		{
			return nullptr;
		}

		if (info.enabledLayerCount > 0 && loadDebugFunctions(instance->_functions, instance->_instance)) {
			VkDebugUtilsMessengerCreateInfoEXT messenger{ VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT };
			messenger.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
			messenger.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
			messenger.pfnUserCallback = onMessage;
			// The engine works without its messages: a failure is only a warning.
			const VkResult messengerResult = instance->_functions.vkCreateDebugUtilsMessengerEXT(instance->_instance, &messenger, nullptr, &instance->_messenger);
			if (messengerResult != VK_SUCCESS) {
				LATTICE_LOG_WARN(Renderer, "The messages of the Vulkan validation layer will not be in the log (VkResult {})", static_cast<int>(messengerResult));
			}
		}

		return instance;
	}

	Instance::~Instance()
	{
		// In the reverse order of their creation: the messenger comes from the instance.
		if (_messenger != VK_NULL_HANDLE) {
			_functions.vkDestroyDebugUtilsMessengerEXT(_instance, _messenger, nullptr);
		}
		// Null when create() stopped before the instance existed: there is nothing to destroy.
		if (_functions.vkDestroyInstance != nullptr) {
			_functions.vkDestroyInstance(_instance, nullptr);
		}
	}
}