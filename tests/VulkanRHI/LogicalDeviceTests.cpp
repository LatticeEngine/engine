#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"
#include "Vulkan/PhysicalDevice.h"

// ADR-0027, section 5: the connection with the graphics card.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::vulkan::Instance;
	using lattice::vulkan::LogicalDevice;
	using lattice::vulkan::PhysicalDevice;
	using lattice::vulkan::pickPhysicalDevice;

	// Keeps the warnings and the errors of the Renderer: in Debug, those of the validation layer too.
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

	class VulkanLogicalDevice : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			instance = Instance::create();
			ASSERT_NE(instance, nullptr);
			card = pickPhysicalDevice(*instance);
			ASSERT_TRUE(card.has_value());
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
		}

		void TearDown() override { Logger::getInstance().clearSinks(); }

		std::unique_ptr<Instance> instance;
		std::optional<PhysicalDevice> card;
		std::vector<std::string> messages;
	};

	VKAPI_ATTR VkResult VKAPI_CALL refuseDevice(VkPhysicalDevice, const VkDeviceCreateInfo*, const VkAllocationCallbacks*, VkDevice*)
	{
		return VK_ERROR_FEATURE_NOT_PRESENT;
	}
}

TEST_F(VulkanLogicalDevice, IsCreatedWithItsQueuesAndNoValidationMessage)
{
	std::unique_ptr<LogicalDevice> device = LogicalDevice::create(*instance, *card);
	ASSERT_NE(device, nullptr) << (messages.empty() ? "" : messages.front());
	EXPECT_NE(device->handle(), VkDevice{ VK_NULL_HANDLE });
	EXPECT_NE(device->graphicsQueue(), VkQueue{ VK_NULL_HANDLE });
	EXPECT_NE(device->computeQueue(), VkQueue{ VK_NULL_HANDLE });
	EXPECT_EQ(device->graphicsQueue() == device->computeQueue(), card->families.graphics == card->families.compute);

	// Destroying it is checked too.
	device.reset();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanLogicalDevice, HasOneQueueWhenNoFamilyIsApart)
{
	card->families.compute = card->families.graphics;
	std::unique_ptr<LogicalDevice> device = LogicalDevice::create(*instance, *card);
	ASSERT_NE(device, nullptr) << (messages.empty() ? "" : messages.front());
	EXPECT_NE(device->graphicsQueue(), VkQueue{ VK_NULL_HANDLE });
	EXPECT_EQ(device->computeQueue(), device->graphicsQueue());
	device.reset();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanLogicalDevice, ARefusalIsLogged)
{
	// The table is const only for its users: the instance of the test is not.
	const_cast<lattice::vulkan::Functions&>(instance->functions()).vkCreateDevice = refuseDevice;
	EXPECT_EQ(LogicalDevice::create(*instance, *card), nullptr);
	ASSERT_EQ(messages.size(), 1u);
	EXPECT_NE(messages.front().find(card->name), std::string::npos) << messages.front();
}
