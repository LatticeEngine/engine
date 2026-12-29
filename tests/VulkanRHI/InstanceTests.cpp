#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "Vulkan/Instance.h"

// ADR-0027, section 5: the connection between the engine and Vulkan.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::vulkan::Instance;

	// Keeps the warnings and the errors of the Renderer.
	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& messages) : _messages(messages) {}
		void write(Level level, Category category, std::string_view message, std::string_view) override
		{
			if (category == Category::Renderer && level >= Level::Warn)
				_messages.emplace_back(message);
		}
	private:
		std::vector<std::string>& _messages;
	};

	class VulkanInstance : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
		}
	};
}

TEST_F(VulkanInstance, IsCreatedWithItsFunctions)
{
	const std::unique_ptr<Instance> instance = Instance::create();
	ASSERT_NE(instance, nullptr);
	EXPECT_NE(instance->handle(), VkInstance{ VK_NULL_HANDLE });
	EXPECT_NE(instance->functions().vkCreateInstance, nullptr);
	EXPECT_NE(instance->functions().vkDestroyInstance, nullptr);
}

TEST_F(VulkanInstance, TheValidationLayerIsOnInDebug)
{
	// The layer is a DLL, which Vulkan loads in the program for as long as an instance uses it.
	const wchar_t* const layer = L"VkLayer_khronos_validation.dll";
	const std::unique_ptr<Instance> instance = Instance::create();
	ASSERT_NE(instance, nullptr);
#ifdef NDEBUG
	EXPECT_EQ(GetModuleHandleW(layer), nullptr);
#else
	std::uint32_t count = 0;
	ASSERT_EQ(instance->functions().vkEnumerateInstanceLayerProperties(&count, nullptr), VK_SUCCESS);
	std::vector<VkLayerProperties> layers(count);
	ASSERT_EQ(instance->functions().vkEnumerateInstanceLayerProperties(&count, layers.data()), VK_SUCCESS);
	const bool isInstalled = std::any_of(layers.begin(), layers.end(), [](const VkLayerProperties& properties) {
		return std::strcmp(properties.layerName, "VK_LAYER_KHRONOS_validation") == 0;
	});
	if (!isInstalled)
		GTEST_SKIP() << "the validation layer is not installed: it comes with the Vulkan SDK";
	EXPECT_NE(GetModuleHandleW(layer), nullptr);
#endif
}

TEST_F(VulkanInstance, AWrongCallIsExplainedInTheLog)
{
	std::vector<std::string> messages;
	Logger& logger = Logger::getInstance();
	logger.clearSinks();
	logger.addSink(std::make_unique<CaptureSink>(messages));
	{
		const std::unique_ptr<Instance> instance = Instance::create();
		if (instance != nullptr && instance->functions().vkCreateDebugUtilsMessengerEXT != nullptr) {
			EXPECT_TRUE(messages.empty()) << messages.front();	// our own calls are right

			// The structure says nothing of what it wants: Vulkan needs at least one severity, one type and a function.
			VkDebugUtilsMessengerCreateInfoEXT info{ VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT };
			VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
			const VkResult result = instance->functions().vkCreateDebugUtilsMessengerEXT(instance->handle(), &info, nullptr, &messenger);
			if (result == VK_SUCCESS)
				instance->functions().vkDestroyDebugUtilsMessengerEXT(instance->handle(), messenger, nullptr);

			EXPECT_TRUE(std::any_of(messages.begin(), messages.end(), [](const std::string& message) {
				return message.starts_with("Vulkan: ") && message.find("messageSeverity") != std::string::npos;
			}));
			if (!messages.empty())
				RecordProperty("message", messages.front());
		}
		else {
			logger.clearSinks();
			GTEST_SKIP() << "the validation layer is off: it needs a Debug build and the Vulkan SDK";
		}
	}
	logger.clearSinks();
}

TEST_F(VulkanInstance, CanBeCreatedAgainOnceDestroyed)
{
	// As when the engine falls back to another backend, then tries again.
	ASSERT_NE(Instance::create(), nullptr);
	EXPECT_NE(Instance::create(), nullptr);
}
