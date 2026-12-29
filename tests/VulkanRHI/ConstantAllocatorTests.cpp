#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/CommandList.h"
#include "Vulkan/ConstantAllocator.h"
#include "Vulkan/Device.h"

// The memory of setConstants. The numbers of the frames are given by hand, except in the last tests.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::vulkan::ConstantAllocator;
	using lattice::vulkan::Device;
	using Allocation = ConstantAllocator::Allocation;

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

	class VulkanConstants : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
			device = Device::create();
			ASSERT_NE(device, nullptr);
			allocator = std::make_unique<ConstantAllocator>(device->instance(), device->card(), device->logicalDevice(), device->memory());
		}

		void TearDown() override
		{
			allocator.reset();
			device.reset();		// the validation layer names here the pages that were not destroyed
			EXPECT_TRUE(messages.empty()) << messages.front();
			Logger::getInstance().clearSinks();
		}

		std::vector<std::string> messages;
		std::unique_ptr<Device> device;
		std::unique_ptr<ConstantAllocator> allocator;
	};

	constexpr std::uint32_t kLargestInAPage = ConstantAllocator::kPageSize / ConstantAllocator::kMaxAllocation;
}

TEST_F(VulkanConstants, FollowEachOtherInAPage)
{
	EXPECT_EQ(allocator->pageCount(), 0u);
	const std::optional<Allocation> first = allocator->allocate(300);
	const std::optional<Allocation> second = allocator->allocate(1);
	const std::optional<Allocation> third = allocator->allocate(256);
	ASSERT_TRUE(first && second && third);
	EXPECT_EQ(first->offset, 0u);
	EXPECT_EQ(second->offset, 512u);
	EXPECT_EQ(third->offset, 768u);
	EXPECT_EQ(second->page, first->page);
	EXPECT_EQ(second->bytes, first->bytes + 512);
	EXPECT_EQ(allocator->pageCount(), 1u);

	const std::uint32_t written = 42;
	std::uint32_t read = 0;
	std::memcpy(third->bytes + 252, &written, 4);
	std::memcpy(&read, third->bytes + 252, 4);
	EXPECT_EQ(read, written);
}

TEST_F(VulkanConstants, AWrongSizeIsRefused)
{
	EXPECT_FALSE(allocator->allocate(0).has_value());
	EXPECT_FALSE(allocator->allocate(ConstantAllocator::kMaxAllocation + 1).has_value());
	ASSERT_EQ(messages.size(), 2u);
	EXPECT_NE(messages[1].find("65537"), std::string::npos);
	messages.clear();
	EXPECT_EQ(allocator->pageCount(), 0u);
}

TEST_F(VulkanConstants, AFullPageGivesWayToAnother)
{
	const std::optional<Allocation> first = allocator->allocate(256);
	for (std::uint32_t i = 0; i + 1 < kLargestInAPage; ++i)
		ASSERT_TRUE(allocator->allocate(ConstantAllocator::kMaxAllocation).has_value());
	EXPECT_EQ(allocator->pageCount(), 1u);
	const std::optional<Allocation> last = allocator->allocate(ConstantAllocator::kMaxAllocation);	// 256 bytes too many
	ASSERT_TRUE(first && last);
	EXPECT_EQ(allocator->pageCount(), 2u);
	EXPECT_EQ(last->offset, 0u);
	EXPECT_NE(last->page, first->page);
}

TEST_F(VulkanConstants, APageComesBackOnceItsFrameIsFinished)
{
	const std::optional<Allocation> first = allocator->allocate(16);
	allocator->retire(1);
	const std::optional<Allocation> second = allocator->allocate(16);
	allocator->retire(2);
	ASSERT_TRUE(first && second);
	EXPECT_NE(second->page, first->page);

	allocator->releaseCompleted(0);
	allocator->releaseCompleted(1);		// the first only
	const std::optional<Allocation> third = allocator->allocate(16);
	ASSERT_TRUE(third.has_value());
	EXPECT_EQ(third->page, first->page);
	EXPECT_EQ(third->offset, 0u);
	EXPECT_EQ(allocator->pageCount(), 2u);
}

TEST_F(VulkanConstants, TheDeviceUsesItsPagesAgain)
{
	const std::unique_ptr<lattice::rhi::CommandList> list = device->createCommandList();
	for (std::uint32_t frame = 0; frame < 10; ++frame) {
		device->beginFrame();
		list->begin();
		list->setConstants(0, frame);
		list->end();
		device->submit(*list);
		device->endFrame();
	}
	EXPECT_LE(device->constants().pageCount(), lattice::rhi::kFramesInFlight + 1);
	device->waitIdle();
}
