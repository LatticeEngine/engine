#include <gtest/gtest.h>

#include <cstdint>
#include <type_traits>

#include "Time/Time.h"

// ADR-0013, section 6: Time, the frame's timing as the game reads it.

namespace {
	using lattice::core::Time;
}

// elapsed is a double: a float loses the milliseconds after a few hours.
static_assert(std::is_same_v<decltype(Time{}.elapsed), double>);
static_assert(std::is_same_v<decltype(Time{}.deltaTime), float>);
static_assert(std::is_same_v<decltype(Time{}.fixedDeltaTime), float>);
static_assert(std::is_same_v<decltype(Time{}.fixedAlpha), float>);
static_assert(std::is_same_v<decltype(Time{}.frameCount), std::uint64_t>);

TEST(Time, StartsAtZero)
{
	const Time time;
	EXPECT_EQ(time.deltaTime, 0.0f);
	EXPECT_EQ(time.fixedDeltaTime, 0.0f);
	EXPECT_EQ(time.elapsed, 0.0);
	EXPECT_EQ(time.frameCount, 0u);
	EXPECT_EQ(time.fixedAlpha, 0.0f);
}
