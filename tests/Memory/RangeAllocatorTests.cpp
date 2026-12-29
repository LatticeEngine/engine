#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

#include "Memory/RangeAllocator.h"

// ADR-0024, section 2: where the meshes go in the shared buffers. ADR-0027, section 8: where the buffers go in a block of
// video memory. Numbers only, no GPU.

namespace {
	using lattice::memory::RangeAllocator;
}

TEST(MemoryRangeAllocator, GivesPlacesInARow)
{
	RangeAllocator allocator(10);
	EXPECT_EQ(allocator.freeCount(), 10u);
	EXPECT_EQ(allocator.allocate(4), 0u);
	EXPECT_EQ(allocator.allocate(6), 4u);
	EXPECT_EQ(allocator.freeCount(), 0u);
	EXPECT_EQ(allocator.allocate(1), std::nullopt);
}

TEST(MemoryRangeAllocator, NothingLargerThanAHole)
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

TEST(MemoryRangeAllocator, HolesThatTouchBecomeOne)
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

TEST(MemoryRangeAllocator, AnEmptyOneHasNoPlace)
{
	RangeAllocator allocator(0);
	EXPECT_EQ(allocator.allocate(1), std::nullopt);
}

TEST(MemoryRangeAllocator, StartsAtAMultipleOfTheAlignment)
{
	RangeAllocator allocator(20);
	EXPECT_EQ(allocator.allocate(5), 0u);
	EXPECT_EQ(allocator.allocate(4, 4), 8u);		// 5, 6 and 7 are skipped
	EXPECT_EQ(allocator.freeCount(), 11u);
	EXPECT_EQ(allocator.allocate(3), 5u);			// but they stay free
	EXPECT_EQ(allocator.allocate(4, 4), 12u);		// already a multiple: nothing is skipped
	EXPECT_EQ(allocator.allocate(4, 16), 16u);		// up to the last place
	EXPECT_EQ(allocator.freeCount(), 0u);
}

TEST(MemoryRangeAllocator, AHoleMustAlsoHoldWhatIsSkipped)
{
	RangeAllocator allocator(12);
	EXPECT_EQ(allocator.allocate(5), 0u);			// 7 free places from 5
	EXPECT_EQ(allocator.allocate(5, 4), std::nullopt);	// from 8, there are only 4
	EXPECT_EQ(allocator.allocate(1, 16), std::nullopt);	// 16 is outside
	EXPECT_EQ(allocator.freeCount(), 7u);			// a refusal changes nothing
	EXPECT_EQ(allocator.allocate(4, 4), 8u);
}

TEST(MemoryRangeAllocator, WhatWasSkippedJoinsWhatIsGivenBack)
{
	RangeAllocator allocator(16);
	EXPECT_EQ(allocator.allocate(1), 0u);
	EXPECT_EQ(allocator.allocate(4, 8), 8u);	// holes: 1 to 7, and 12 to 15
	allocator.release(8, 4);
	allocator.release(0, 1);
	EXPECT_EQ(allocator.allocate(16), 0u);
}

TEST(MemoryRangeAllocator, ManyRandomCalls)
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
			const std::uint32_t alignment = 1u << (random() % 6);	// 1 to 32
			const std::optional<std::uint32_t> offset = allocator.allocate(count, alignment);

			// The first place that works, found the slow way.
			std::optional<std::uint32_t> expected;
			for (std::uint32_t first = 0; first + count <= kSize && !expected; first += alignment) {
				if (std::find(used.begin() + first, used.begin() + first + count, true) == used.begin() + first + count)
					expected = first;
			}
			ASSERT_EQ(offset, expected) << count << " places, alignment " << alignment;

			if (offset) {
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
