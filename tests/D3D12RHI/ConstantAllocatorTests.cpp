#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "D3D12/ConstantAllocator.h"
#include "D3D12/Device.h"
#include "Logging/Logger.h"

// ADR-0018, section 2: the linear allocator setConstants copies into. The fence values are given
// by hand: the allocator only compares them, it never waits. These tests need a GPU that runs
// Direct3D 12 (the Basic Render Driver on CI counts); without one, they are skipped.

namespace {
	using lattice::Logger;
	using lattice::d3d12::ConstantAllocator;
	using lattice::logging::Category;
	using lattice::logging::Level;

	using Allocation = ConstantAllocator::Allocation;

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category category, std::string_view msg, std::string_view) override
		{
			if (category == Category::Renderer && level >= Level::Error)
				_errors.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
	};

	// A D3D12 device, an allocator on it, and the Renderer errors of the test.
	class D3D12ConstantAllocator : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));

			device = lattice::d3d12::Device::create();
			if (device == nullptr)
				GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
			allocator = std::make_unique<ConstantAllocator>(&device->nativeDevice());
		}

		void TearDown() override
		{
			allocator.reset();
			device.reset();
			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<ConstantAllocator> allocator;
		std::vector<std::string> errors;

	private:
		Level _previousLevel{ Level::Info };
	};

	constexpr std::uint32_t kPageAllocations =
		static_cast<std::uint32_t>(ConstantAllocator::kPageSize / ConstantAllocator::kMaxAllocation);
}

// --- Sizes and addresses ---

TEST_F(D3D12ConstantAllocator, NoPageIsCreatedBeforeTheFirstAllocation)
{
	EXPECT_EQ(allocator->pageCount(), 0u);
}

TEST_F(D3D12ConstantAllocator, AnAllocationIsAlignedTo256Bytes)
{
	const std::optional<Allocation> a = allocator->allocate(16);
	const std::optional<Allocation> b = allocator->allocate(16);
	ASSERT_TRUE(a.has_value());
	ASSERT_TRUE(b.has_value());
	EXPECT_EQ(a->gpu % 256, 0u);
	EXPECT_EQ(b->gpu % 256, 0u);
	EXPECT_EQ(allocator->pageCount(), 1u);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12ConstantAllocator, TheSizeIsRoundedUpTo256Bytes)
{
	EXPECT_EQ(allocator->allocate(1)->size, 256u);
	EXPECT_EQ(allocator->allocate(256)->size, 256u);
	EXPECT_EQ(allocator->allocate(257)->size, 512u);
	EXPECT_EQ(allocator->allocate(64)->size, 256u);
}

TEST_F(D3D12ConstantAllocator, AllocationsFollowEachOtherInThePage)
{
	const std::optional<Allocation> a = allocator->allocate(300);	// 512 bytes
	const std::optional<Allocation> b = allocator->allocate(16);
	ASSERT_TRUE(a.has_value());
	ASSERT_TRUE(b.has_value());
	EXPECT_EQ(b->gpu, a->gpu + 512);
	EXPECT_EQ(b->cpu, a->cpu + 512);
}

TEST_F(D3D12ConstantAllocator, TheCpuPointerCanBeWritten)
{
	const std::optional<Allocation> a = allocator->allocate(64);
	ASSERT_TRUE(a.has_value());
	ASSERT_NE(a->cpu, nullptr);
	const float values[16]{ 1.0f, 2.0f, 3.0f, 4.0f };
	std::memcpy(a->cpu, values, sizeof(values));
	float back = 0.0f;	// a slow read of write-combined memory: fine in a test, never in the engine
	std::memcpy(&back, a->cpu + sizeof(float), sizeof(float));
	EXPECT_EQ(back, 2.0f);
}

// --- Limits ---

TEST_F(D3D12ConstantAllocator, ZeroBytesAreRefused)
{
	EXPECT_FALSE(allocator->allocate(0).has_value());
	EXPECT_EQ(errors.size(), 1u);
	EXPECT_EQ(allocator->pageCount(), 0u);
}

TEST_F(D3D12ConstantAllocator, The64KiBMaximumIsAccepted)
{
	const std::optional<Allocation> a = allocator->allocate(ConstantAllocator::kMaxAllocation);
	ASSERT_TRUE(a.has_value());
	EXPECT_EQ(a->size, 65536u);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12ConstantAllocator, MoreThan64KiBIsRefused)
{
	EXPECT_FALSE(allocator->allocate(ConstantAllocator::kMaxAllocation + 1).has_value());
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("65537"), std::string::npos);
}

// --- Pages ---

TEST_F(D3D12ConstantAllocator, AFullPageMovesToANewOne)
{
	for (std::uint32_t i = 0; i < kPageAllocations; ++i)
		ASSERT_TRUE(allocator->allocate(ConstantAllocator::kMaxAllocation).has_value());
	EXPECT_EQ(allocator->pageCount(), 1u);

	ASSERT_TRUE(allocator->allocate(16).has_value());
	EXPECT_EQ(allocator->pageCount(), 2u);
}

TEST_F(D3D12ConstantAllocator, AnAllocationThatDoesNotFitStartsTheNextPage)
{
	ASSERT_TRUE(allocator->allocate(256).has_value());
	for (std::uint32_t i = 0; i + 1 < kPageAllocations; ++i)
		ASSERT_TRUE(allocator->allocate(ConstantAllocator::kMaxAllocation).has_value());
	// 256 bytes + 15 x 64 KiB used: 64 KiB no longer fit, it goes to a second page, at its start.
	const std::optional<Allocation> last = allocator->allocate(ConstantAllocator::kMaxAllocation);
	ASSERT_TRUE(last.has_value());
	EXPECT_EQ(allocator->pageCount(), 2u);
	EXPECT_EQ(last->gpu % ConstantAllocator::kAlignment, 0u);
}

// --- Frames and fences ---

TEST_F(D3D12ConstantAllocator, EachFrameStartsOnAFreshPage)
{
	const std::optional<Allocation> first = allocator->allocate(16);
	allocator->retire(1);
	const std::optional<Allocation> second = allocator->allocate(16);
	ASSERT_TRUE(first.has_value());
	ASSERT_TRUE(second.has_value());
	EXPECT_EQ(allocator->pageCount(), 2u);
	EXPECT_NE(second->gpu, first->gpu);
}

TEST_F(D3D12ConstantAllocator, ARetiredPageIsNotReusedBeforeItsFenceValue)
{
	ASSERT_TRUE(allocator->allocate(16).has_value());
	allocator->retire(5);
	allocator->releaseCompleted(4);
	ASSERT_TRUE(allocator->allocate(16).has_value());
	EXPECT_EQ(allocator->pageCount(), 2u);
}

TEST_F(D3D12ConstantAllocator, ARetiredPageIsReusedOnceTheGpuHasPassedItsFenceValue)
{
	const std::optional<Allocation> first = allocator->allocate(16);
	allocator->retire(5);
	allocator->releaseCompleted(5);
	const std::optional<Allocation> again = allocator->allocate(16);
	ASSERT_TRUE(first.has_value());
	ASSERT_TRUE(again.has_value());
	EXPECT_EQ(allocator->pageCount(), 1u);
	EXPECT_EQ(again->gpu, first->gpu);	// the same page, from its start
}

TEST_F(D3D12ConstantAllocator, RetiringAFrameWithoutAllocationsDoesNothing)
{
	allocator->retire(1);
	allocator->releaseCompleted(1);
	EXPECT_EQ(allocator->pageCount(), 0u);
}

TEST_F(D3D12ConstantAllocator, PagesOfSeveralFramesAreReleasedInFenceOrder)
{
	ASSERT_TRUE(allocator->allocate(16).has_value());
	allocator->retire(1);
	ASSERT_TRUE(allocator->allocate(16).has_value());
	allocator->retire(2);
	EXPECT_EQ(allocator->pageCount(), 2u);

	// Only frame 1 is done: its page comes back, frame 2's still waits.
	allocator->releaseCompleted(1);
	ASSERT_TRUE(allocator->allocate(16).has_value());
	EXPECT_EQ(allocator->pageCount(), 2u);	// frame 1's page, reused

	// Filling it needs another page: frame 2's is not free, so a third one is created.
	for (std::uint32_t i = 0; i < kPageAllocations; ++i)
		ASSERT_TRUE(allocator->allocate(ConstantAllocator::kMaxAllocation).has_value());
	EXPECT_EQ(allocator->pageCount(), 3u);
}

// --- In the device: endFrame retires, beginFrame and waitIdle take back ---

TEST_F(D3D12ConstantAllocator, TheDeviceRecyclesItsPagesFromFrameToFrame)
{
	ConstantAllocator& constants = device->constants();
	for (int frame = 0; frame < 10; ++frame) {
		device->beginFrame();
		ASSERT_TRUE(constants.allocate(64).has_value());
		device->endFrame();
	}
	// One page per frame in flight is enough; without recycling there would be ten.
	EXPECT_LE(constants.pageCount(), lattice::rhi::kFramesInFlight + 1);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12ConstantAllocator, AfterWaitIdleEveryRetiredPageIsFree)
{
	ConstantAllocator& constants = device->constants();
	ASSERT_TRUE(constants.allocate(64).has_value());
	device->endFrame();
	device->waitIdle();
	// The page of the frame comes back: the next allocation needs no new page.
	ASSERT_TRUE(constants.allocate(64).has_value());
	EXPECT_EQ(constants.pageCount(), 1u);
}
