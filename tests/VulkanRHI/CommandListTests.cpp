#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "Vulkan/CommandList.h"
#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"
#include "Vulkan/PhysicalDevice.h"

// ADR-0027, section 7: the commands sent to the graphics card.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::vulkan::CommandList;
	using lattice::vulkan::Functions;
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

	class VulkanCommandList : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			instance = Instance::create();
			ASSERT_NE(instance, nullptr);
			card = pickPhysicalDevice(*instance);
			ASSERT_TRUE(card.has_value());
			device = LogicalDevice::create(*instance, *card);
			ASSERT_NE(device, nullptr);
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
		}

		void TearDown() override { Logger::getInstance().clearSinks(); }

		// The table is const only for its users: the instance of the test is not.
		Functions& functions() { return const_cast<Functions&>(instance->functions()); }

		// The members are destroyed from the last one: the device goes before the instance.
		std::unique_ptr<Instance> instance;
		std::optional<PhysicalDevice> card;
		std::unique_ptr<LogicalDevice> device;
		std::vector<std::string> messages;
	};

	VKAPI_ATTR VkResult VKAPI_CALL refuseBuffer(VkDevice, const VkCommandBufferAllocateInfo*, VkCommandBuffer*)
	{
		return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}

	VKAPI_ATTR VkResult VKAPI_CALL failedRecording(VkCommandBuffer)
	{
		return VK_ERROR_OUT_OF_HOST_MEMORY;
	}
}

TEST_F(VulkanCommandList, IsWrittenAgainAndAgainForEachFamily)
{
	for (const std::uint32_t family : { card->families.graphics, card->families.compute }) {
		SCOPED_TRACE(family);
		const std::unique_ptr<CommandList> list = CommandList::create(*instance, *device, family);
		ASSERT_NE(list, nullptr);
		EXPECT_NE(list->handle(), VkCommandBuffer{ VK_NULL_HANDLE });
		for (int frame = 0; frame < 3; ++frame) {
			list->begin();
			list->end();
		}
	}
	// The validation layer complains if a pool is still there when the device goes.
	device.reset();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanCommandList, DoesNotTouchTheRecordingOfTheFrameBefore)
{
	const std::unique_ptr<CommandList> list = CommandList::create(*instance, *device, card->families.graphics);
	ASSERT_NE(list, nullptr);
	std::vector<VkCommandBuffer> recordings;
	for (std::uint32_t frame = 0; frame < lattice::rhi::kFramesInFlight + 1; ++frame) {
		list->begin();
		list->end();
		recordings.push_back(list->handle());
	}
	EXPECT_NE(recordings[0], recordings[1]);
	EXPECT_EQ(recordings.front(), recordings.back());
}

TEST_F(VulkanCommandList, LeavesNothingWhenItsCreationFails)
{
	functions().vkAllocateCommandBuffers = refuseBuffer;
	EXPECT_EQ(CommandList::create(*instance, *device, card->families.graphics), nullptr);
	EXPECT_EQ(messages.size(), 1u);

	messages.clear();
	device.reset();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanCommandList, AFailedRecordingIsLogged)
{
	functions().vkEndCommandBuffer = failedRecording;
	const std::unique_ptr<CommandList> list = CommandList::create(*instance, *device, card->families.graphics);
	ASSERT_NE(list, nullptr);
	list->begin();
	EXPECT_TRUE(messages.empty()) << messages.front();
	list->end();
	EXPECT_EQ(messages.size(), 1u);
}
