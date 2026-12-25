#include <gtest/gtest.h>

#include <chrono>
#include <thread>

#include "Time/Clock.h"

// ADR-0013, section 6, and ADR-0014 (Clock is in Core): Clock, on std::chrono::steady_clock.
//
//   double tick()       seconds since the previous tick (or since construction / reset)
//   double elapsed()    seconds since construction / reset, without ticking
//   void reset()
//
// These tests sleep: the bounds below are generous on the upper side, a busy machine can
// sleep longer than asked, never shorter.

namespace {
	using lattice::core::Clock;
	using namespace std::chrono_literals;

	constexpr double SLEEP = 0.020;
	constexpr double MARGIN = 0.001;	// the clock and sleep_for do not round the same way
}

TEST(Clock, FirstTickIsTheTimeSinceConstruction)
{
	Clock clock;
	std::this_thread::sleep_for(20ms);
	const double dt = clock.tick();
	EXPECT_GE(dt, SLEEP - MARGIN);
	EXPECT_LT(dt, 1.0);
}

TEST(Clock, TickIsTheTimeSinceThePreviousTick)
{
	Clock clock;
	std::this_thread::sleep_for(20ms);
	(void)clock.tick();
	const double immediately = clock.tick();
	EXPECT_GE(immediately, 0.0);
	EXPECT_LT(immediately, SLEEP);	// the 20 ms before the first tick are not counted again

	std::this_thread::sleep_for(20ms);
	EXPECT_GE(clock.tick(), SLEEP - MARGIN);
}

TEST(Clock, NeverNegative)
{
	Clock clock;
	for (int i = 0; i < 10000; ++i)
		ASSERT_GE(clock.tick(), 0.0);
}

TEST(Clock, ElapsedDoesNotTick)
{
	Clock clock;
	std::this_thread::sleep_for(20ms);
	const double elapsed = clock.elapsed();
	EXPECT_GE(elapsed, SLEEP - MARGIN);
	// tick() still measures from construction: elapsed() did not move it.
	EXPECT_GE(clock.tick(), elapsed);
}

TEST(Clock, ElapsedIsTheSumOfTheTicks)
{
	Clock clock;
	double sum = 0.0;
	for (int i = 0; i < 3; ++i) {
		std::this_thread::sleep_for(5ms);
		sum += clock.tick();
	}
	const double elapsed = clock.elapsed();
	const double sinceLastTick = clock.tick();
	// Only the time since the last tick is missing from the sum. It is measured, not guessed: a busy machine can stop the
	// test here for a while. The sum of rounded numbers can be off by its last bits.
	constexpr double ROUNDING = 1e-9;
	EXPECT_GE(elapsed, sum - ROUNDING);
	EXPECT_LE(elapsed, sum + sinceLastTick + ROUNDING);
}

TEST(Clock, ResetStartsAgain)
{
	Clock clock;
	std::this_thread::sleep_for(20ms);
	clock.reset();
	EXPECT_LT(clock.elapsed(), SLEEP);
	EXPECT_LT(clock.tick(), SLEEP);
}
