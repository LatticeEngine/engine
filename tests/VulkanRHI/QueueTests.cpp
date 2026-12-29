#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "Logging/Logger.h"
#include "Vulkan/CommandList.h"
#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"
#include "Vulkan/PhysicalDevice.h"
#include "Vulkan/Queue.h"

// ADR-0027, section 7: the queues of the graphics card, and who waits for whom. The lists are empty, but the GPU runs them.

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
	using lattice::vulkan::Queue;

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

	class VulkanQueue : public testing::Test {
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

		std::unique_ptr<CommandList> emptyList(std::uint32_t family) const
		{
			std::unique_ptr<CommandList> list = CommandList::create(*instance, *device, family);
			if (list != nullptr) {
				list->begin();
				list->end();
			}
			return list;
		}

		// The members are destroyed from the last one: the device goes before the instance.
		std::unique_ptr<Instance> instance;
		std::optional<PhysicalDevice> card;
		std::unique_ptr<LogicalDevice> device;
		std::vector<std::string> messages;
	};

	VKAPI_ATTR VkResult VKAPI_CALL refuseSubmit(VkQueue, std::uint32_t, const VkSubmitInfo2*, VkFence)
	{
		return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}
}

TEST_F(VulkanQueue, CountsTheListsThatTheGpuHasFinished)
{
	struct Case { VkQueue queue; std::uint32_t family; };
	for (const Case& c : { Case{ device->graphicsQueue(), card->families.graphics }, Case{ device->computeQueue(), card->families.compute } }) {
		SCOPED_TRACE(c.family);
		const std::unique_ptr<Queue> queue = Queue::create(*instance, *device, c.queue);
		ASSERT_NE(queue, nullptr);
		EXPECT_EQ(queue->lastList(), 0u);
		EXPECT_EQ(queue->completedList(), 0u);
		queue->wait(0);	// nothing to wait for: it returns at once

		std::vector<std::unique_ptr<CommandList>> lists;
		for (std::uint64_t number = 1; number <= 3; ++number) {
			lists.push_back(emptyList(c.family));
			ASSERT_NE(lists.back(), nullptr);
			EXPECT_EQ(queue->execute(lists.back()->handle()), number);
			EXPECT_EQ(queue->lastList(), number);
		}
		queue->wait(3);
		EXPECT_EQ(queue->completedList(), 3u);
	}
	device.reset();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanQueue, OneWaitsForAListOfTheOther)
{
	if (card->families.compute == card->families.graphics)
		GTEST_SKIP() << "this card has only one queue: it cannot wait for itself";
	const std::unique_ptr<Queue> graphics = Queue::create(*instance, *device, device->graphicsQueue());
	const std::unique_ptr<Queue> compute = Queue::create(*instance, *device, device->computeQueue());
	ASSERT_NE(graphics, nullptr);
	ASSERT_NE(compute, nullptr);
	const std::unique_ptr<CommandList> drawn = emptyList(card->families.graphics);
	const std::unique_ptr<CommandList> computed = emptyList(card->families.compute);
	const std::unique_ptr<CommandList> next = emptyList(card->families.compute);
	ASSERT_TRUE(drawn && computed && next);

	// The list to wait for is not sent yet: only a test does that, to see that the GPU really waits.
	compute->waitForList(*graphics, 1);
	EXPECT_EQ(compute->execute(computed->handle()), 1u);
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	EXPECT_EQ(compute->completedList(), 0u);

	EXPECT_EQ(graphics->execute(drawn->handle()), 1u);
	compute->wait(1);
	EXPECT_EQ(compute->completedList(), 1u);
	EXPECT_EQ(graphics->completedList(), 1u);

	EXPECT_EQ(compute->execute(next->handle()), 2u);
	compute->wait(2);
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanQueue, AListThatIsNotSentHasNoNumber)
{
	// The table is const only for its users: the instance of the test is not.
	const_cast<Functions&>(instance->functions()).vkQueueSubmit2 = refuseSubmit;
	const std::unique_ptr<Queue> queue = Queue::create(*instance, *device, device->graphicsQueue());
	ASSERT_NE(queue, nullptr);
	const std::unique_ptr<CommandList> list = emptyList(card->families.graphics);
	ASSERT_NE(list, nullptr);
	EXPECT_EQ(queue->execute(list->handle()), 0u);
	EXPECT_EQ(queue->lastList(), 0u);
	EXPECT_EQ(messages.size(), 1u);
	queue->wait(queue->lastList());	// does not block for ever
}
