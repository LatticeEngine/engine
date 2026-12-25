#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

#include "Renderer/RangeAllocator.h"

// ADR-0024, section 2: where the meshes go in the shared buffers. Numbers only, no GPU.

namespace {
	using lattice::renderer::RangeAllocator;
}

TEST(RendererRangeAllocator, GivesPlacesInARow)
{
	RangeAllocator allocator(10);
	EXPECT_EQ(allocator.freeCount(), 10u);
	EXPECT_EQ(allocator.allocate(4), 0u);
	EXPECT_EQ(allocator.allocate(6), 4u);
	EXPECT_EQ(allocator.freeCount(), 0u);
	EXPECT_EQ(allocator.allocate(1), std::nullopt);
}

TEST(RendererRangeAllocator, NothingLargerThanAHole)
{
	RangeAllocator allocator(10);
	EXPECT_EQ(allocator.allocate(11), std::nullopt);
	EXPECT_EQ(allocator.allocate(4), 0u);
	EXPECT_EQ(allocator.allocate(4), 4u);
	allocator.release(0, 4);
	EXPECT_EQ(allocator.freeCount(), 6u);
	EXPECT_EQ(allocator.allocate(5), std::nullopt);	// 4 places, then 2, but not in a row
	EXPECT_EQ(allocator.allocate(2), 0u);			// the first hole that is large enough
}

TEST(RendererRangeAllocator, HolesThatTouchBecomeOne)
{
	// Three neighbours given back in each order: before, after, and between two holes.
	for (const std::vector<std::uint32_t>& order : { std::vector<std::uint32_t>{ 0, 1, 2 }, { 2, 1, 0 }, { 0, 2, 1 }, { 1, 0, 2 }, { 1, 2, 0 } }) {
		RangeAllocator allocator(9);
		for (int i = 0; i < 3; ++i)
			ASSERT_TRUE(allocator.allocate(3).has_value());
		for (const std::uint32_t place : order)
			allocator.release(place * 3, 3);
		EXPECT_EQ(allocator.allocate(9), 0u);
	}
}

TEST(RendererRangeAllocator, AnEmptyOneHasNoPlace)
{
	RangeAllocator allocator(0);
	EXPECT_EQ(allocator.allocate(1), std::nullopt);
}

TEST(RendererRangeAllocator, ManyRandomCalls)
{
	constexpr std::uint32_t kSize = 1000;
	RangeAllocator allocator(kSize);
	std::vector<bool> used(kSize, false);
	struct Range {
		std::uint32_t offset;
		std::uint32_t count;
	};
	std::vector<Range> ranges;
	std::mt19937 random(42);	// the same numbers each time
	for (int i = 0; i < 5000; ++i) {
		if (random() % 5 < 3) {
			const std::uint32_t count = 1 + random() % 60;
			if (const std::optional<std::uint32_t> offset = allocator.allocate(count)) {
				ASSERT_LE(*offset + count, kSize);
				for (std::uint32_t place = *offset; place < *offset + count; ++place) {
					ASSERT_FALSE(used[place]);
					used[place] = true;
				}
				ranges.push_back({ *offset, count });
			}
		}
		else if (!ranges.empty()) {
			const std::size_t chosen = random() % ranges.size();
			const Range range = ranges[chosen];
			ranges.erase(ranges.begin() + static_cast<std::ptrdiff_t>(chosen));
			allocator.release(range.offset, range.count);
			for (std::uint32_t place = range.offset; place < range.offset + range.count; ++place)
				used[place] = false;
		}
		ASSERT_EQ(allocator.freeCount(), static_cast<std::uint32_t>(std::count(used.begin(), used.end(), false)));
	}
	for (const Range& range : ranges)
		allocator.release(range.offset, range.count);
	EXPECT_EQ(allocator.allocate(kSize), 0u);
}
