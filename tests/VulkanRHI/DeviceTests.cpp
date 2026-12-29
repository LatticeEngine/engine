#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "Logging/Logger.h"
#include "Vulkan/Device.h"

// ADR-0027: the Vulkan backend, as the engine sees it.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Backend;
	using lattice::rhi::QueueType;
	using lattice::rhi::SyncPoint;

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

	class VulkanDevice : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
			device = lattice::vulkan::Device::create();
			ASSERT_NE(device, nullptr);
		}

		void TearDown() override { Logger::getInstance().clearSinks(); }

		std::vector<std::string> messages;
		std::unique_ptr<lattice::rhi::Device> device;	// the engine only knows this class
	};
}

TEST_F(VulkanDevice, StartsAndStopsWithoutAValidationMessage)
{
	EXPECT_EQ(device->backend(), Backend::Vulkan);
	EXPECT_FALSE(device->adapterName().empty());
	RecordProperty("card", std::string(device->adapterName()));
	device->waitIdle();	// nothing was sent: it returns at once

	device.reset();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanDevice, SaysWhatItDoesNotHaveYet)
{
	const lattice::rhi::PipelineHandle pipeline = device->createPipeline({});
	EXPECT_EQ(pipeline, lattice::rhi::PipelineHandle{});
	ASSERT_EQ(messages.size(), 1u);
	EXPECT_NE(messages.front().find("pipeline"), std::string::npos) << messages.front();
}

TEST_F(VulkanDevice, CountsItsFrames)
{
	EXPECT_EQ(device->currentFrame(), 1u);
	EXPECT_EQ(device->completedFrame(), 0u);

	// More than kFramesInFlight, so that each place comes back. Nothing is sent: a frame is finished as soon as it ends.
	for (std::uint64_t frame = 1; frame <= 5; ++frame) {
		device->beginFrame();
		EXPECT_EQ(device->currentFrame(), frame);
		EXPECT_EQ(device->completedFrame(), frame - 1);
		device->endFrame();
		EXPECT_EQ(device->completedFrame(), frame);
	}

	device->waitIdle();	// goes to the next frame too
	EXPECT_EQ(device->currentFrame(), 7u);
	EXPECT_EQ(device->completedFrame(), 6u);
	EXPECT_TRUE(messages.empty()) << messages.front();
}

namespace {
	// Stops the graphics queue until open(): what is sent after it waits, as behind a very long frame.
	class Gate {
	public:
		explicit Gate(const lattice::vulkan::Device& device)
			: _functions(device.instance().functions()), _device(device.logicalDevice().handle())
		{
			_signal = reinterpret_cast<PFN_vkSignalSemaphore>(_functions.vkGetInstanceProcAddr(device.instance().handle(), "vkSignalSemaphore"));
			VkSemaphoreTypeCreateInfo type{ VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO };
			type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
			VkSemaphoreCreateInfo info{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
			info.pNext = &type;
			EXPECT_EQ(_functions.vkCreateSemaphore(_device, &info, nullptr, &_semaphore), VK_SUCCESS);

			VkSemaphoreSubmitInfo wait{ VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO };
			wait.semaphore = _semaphore;
			wait.value = 1;
			wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
			VkSubmitInfo2 submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
			submit.waitSemaphoreInfoCount = 1;
			submit.pWaitSemaphoreInfos = &wait;
			EXPECT_EQ(_functions.vkQueueSubmit2(device.logicalDevice().graphicsQueue(), 1, &submit, VK_NULL_HANDLE), VK_SUCCESS);
		}
		// The GPU must have finished what came after open().
		~Gate() { _functions.vkDestroySemaphore(_device, _semaphore, nullptr); }
		Gate(const Gate&) = delete;
		Gate& operator=(const Gate&) = delete;

		void open()
		{
			VkSemaphoreSignalInfo info{ VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO };
			info.semaphore = _semaphore;
			info.value = 1;
			EXPECT_EQ(_signal(_device, &info), VK_SUCCESS);
		}
	private:
		lattice::vulkan::Functions _functions;
		VkDevice _device{ VK_NULL_HANDLE };
		VkSemaphore _semaphore{ VK_NULL_HANDLE };
		PFN_vkSignalSemaphore _signal{ nullptr };
	};
}

TEST_F(VulkanDevice, WaitsForTheFrameThatUsedTheSamePlace)
{
	const std::unique_ptr<lattice::rhi::CommandList> list = device->createCommandList();
	ASSERT_NE(list, nullptr);
	{
		Gate gate(static_cast<lattice::vulkan::Device&>(*device));

		// The frames that can be prepared in advance: beginFrame() does not wait.
		for (std::uint32_t frame = 1; frame <= lattice::rhi::kFramesInFlight; ++frame) {
			device->beginFrame();
			list->begin();
			list->end();
			EXPECT_EQ(device->submit(*list).value, frame);
			device->endFrame();
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		EXPECT_EQ(device->completedFrame(), 0u);

		// The next one takes the place of the first, which the GPU has not finished.
		std::atomic<bool> opened{ false };
		std::thread opener([&] {
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
			opened = true;
			gate.open();
		});
		device->beginFrame();
		EXPECT_TRUE(opened);
		EXPECT_GE(device->completedFrame(), 1u);
		device->endFrame();
		opener.join();
		device->waitIdle();
	}
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanDevice, SendsEachListToItsQueue)
{
	const std::unique_ptr<lattice::rhi::CommandList> draws = device->createCommandList();
	const std::unique_ptr<lattice::rhi::CommandList> dispatches = device->createCommandList(QueueType::Compute);
	ASSERT_NE(draws, nullptr);
	ASSERT_NE(dispatches, nullptr);

	for (std::uint64_t frame = 1; frame <= 4; ++frame) {
		device->beginFrame();
		dispatches->begin();
		dispatches->end();
		const SyncPoint computed = device->submit(*dispatches);
		EXPECT_EQ(computed.queue, QueueType::Compute);
		EXPECT_EQ(computed.value, frame);

		draws->begin();
		draws->end();
		const SyncPoint drawn = device->submit(*draws, { computed });	// waits for the other queue
		EXPECT_EQ(drawn.queue, QueueType::Graphics);
		EXPECT_EQ(drawn.value, frame);
		device->endFrame();
	}
	device->waitIdle();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanDevice, DoesNotWaitForAListThatWasNeverSent)
{
	const std::unique_ptr<lattice::rhi::CommandList> list = device->createCommandList();
	ASSERT_NE(list, nullptr);
	device->beginFrame();
	list->begin();
	list->end();
	EXPECT_EQ(device->submit(*list, { SyncPoint{ QueueType::Compute, 5 } }).value, 1u);
	device->endFrame();
	device->waitIdle();	// would block for ever
	ASSERT_EQ(messages.size(), 1u);
	EXPECT_NE(messages.front().find("compute"), std::string::npos) << messages.front();
}
