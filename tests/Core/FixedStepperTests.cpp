#include <gtest/gtest.h>

#include <cmath>

#include "Time/FixedStepper.h"

// ADR-0013, section 7: the fixed time step accumulator ("Fix Your Timestep!", Glenn Fiedler).
//
//   FixedStepper(double step, int maxStepsPerFrame)
//   int advance(double deltaTime)   steps to run this frame, at most maxStepsPerFrame
//   double alpha()                  accumulator / step, in [0, 1)
//   double accumulator(), droppedTime(), step(), maxStepsPerFrame()
//   void reset()

namespace {
	using lattice::core::FixedStepper;

	constexpr double STEP = 0.02;	// 50 Hz, the default: for the tests over many frames
	// 64 Hz: 1/64 and its fractions are exact in binary, so the tests that count exactly do not
	// depend on rounding (4 x 0.005 is not exactly 0.02 in a double).
	constexpr double EXACT = 1.0 / 64.0;
	constexpr double EPS = 1e-12;
}

// =============================================================================================
// Construction
// =============================================================================================

TEST(FixedStepper, StartsEmpty)
{
	const FixedStepper stepper(STEP, 5);
	EXPECT_DOUBLE_EQ(stepper.step(), STEP);
	EXPECT_EQ(stepper.maxStepsPerFrame(), 5);
	EXPECT_DOUBLE_EQ(stepper.accumulator(), 0.0);
	EXPECT_DOUBLE_EQ(stepper.alpha(), 0.0);
	EXPECT_DOUBLE_EQ(stepper.droppedTime(), 0.0);
}

// =============================================================================================
// advance
// =============================================================================================

TEST(FixedStepper, ZeroDeltaRunsNothing)
{
	FixedStepper stepper(STEP, 5);
	EXPECT_EQ(stepper.advance(0.0), 0);
	EXPECT_DOUBLE_EQ(stepper.accumulator(), 0.0);
}

TEST(FixedStepper, NegativeDeltaCountsAsZero)
{
	FixedStepper stepper(EXACT, 5);
	stepper.advance(EXACT / 2);
	EXPECT_EQ(stepper.advance(-1.0), 0);
	EXPECT_NEAR(stepper.accumulator(), EXACT / 2, EPS);
}

TEST(FixedStepper, LessThanAStepIsKept)
{
	FixedStepper stepper(EXACT, 5);
	EXPECT_EQ(stepper.advance(EXACT / 4), 0);
	EXPECT_EQ(stepper.advance(EXACT / 4), 0);
	EXPECT_EQ(stepper.advance(EXACT / 4), 0);
	EXPECT_NEAR(stepper.accumulator(), 0.75 * EXACT, EPS);
	EXPECT_NEAR(stepper.alpha(), 0.75, 1e-6);

	EXPECT_EQ(stepper.advance(EXACT / 4), 1);	// a whole step reached
	EXPECT_NEAR(stepper.accumulator(), 0.0, EPS);
	EXPECT_NEAR(stepper.alpha(), 0.0, 1e-6);
}

TEST(FixedStepper, ExactlyOneStep)
{
	FixedStepper stepper(EXACT, 5);
	EXPECT_EQ(stepper.advance(EXACT), 1);
	EXPECT_NEAR(stepper.accumulator(), 0.0, EPS);
}

TEST(FixedStepper, SeveralStepsInOneFrame)
{
	FixedStepper stepper(EXACT, 5);
	EXPECT_EQ(stepper.advance(3.5 * EXACT), 3);	// 3 steps, half a step left
	EXPECT_NEAR(stepper.accumulator(), 0.5 * EXACT, EPS);
	EXPECT_NEAR(stepper.alpha(), 0.5, 1e-6);
	EXPECT_DOUBLE_EQ(stepper.droppedTime(), 0.0);
}

TEST(FixedStepper, TheRemainderCarriesOver)
{
	FixedStepper stepper(EXACT, 5);
	EXPECT_EQ(stepper.advance(0.75 * EXACT), 0);
	EXPECT_EQ(stepper.advance(0.75 * EXACT), 1);	// 1.5: one step, 0.5 left
	EXPECT_EQ(stepper.advance(0.75 * EXACT), 1);	// 1.25: one step, 0.25 left
	EXPECT_NEAR(stepper.accumulator(), 0.25 * EXACT, EPS);
}

TEST(FixedStepper, AlphaStaysBelowOne)
{
	FixedStepper stepper(STEP, 5);
	for (int i = 0; i < 1000; ++i) {
		stepper.advance(0.0137);
		EXPECT_GE(stepper.alpha(), 0.0);
		EXPECT_LT(stepper.alpha(), 1.0);
	}
}

TEST(FixedStepper, DeltaEqualToTheStepGivesOneStepEveryFrame)
{
	// No drift: one step per frame, every frame.
	FixedStepper stepper(STEP, 5);
	for (int i = 0; i < 10000; ++i)
		ASSERT_EQ(stepper.advance(STEP), 1) << "frame " << i;
}

TEST(FixedStepper, SixtyFramesPerSecondGiveFiftyStepsPerSecond)
{
	// 60 Hz frames, 50 Hz steps: over 10 seconds, 500 steps (one fewer if the rounding of the
	// last frame falls just short), never more than one step per frame.
	FixedStepper stepper(STEP, 5);
	int total = 0;
	for (int i = 0; i < 600; ++i) {
		const int steps = stepper.advance(1.0 / 60.0);
		EXPECT_LE(steps, 1);
		total += steps;
	}
	EXPECT_GE(total, 499);
	EXPECT_LE(total, 500);
}

TEST(FixedStepper, HighFrameRateRunsAStepEveryFewFrames)
{
	// 240 Hz frames: a step every 4.8 frames on average.
	FixedStepper stepper(STEP, 5);
	int total = 0;
	for (int i = 0; i < 2400; ++i)	// 10 s
		total += stepper.advance(1.0 / 240.0);
	EXPECT_GE(total, 499);
	EXPECT_LE(total, 500);
}

// =============================================================================================
// The limit: the spiral of death
// =============================================================================================

TEST(FixedStepper, AtMostMaxStepsPerFrame)
{
	FixedStepper stepper(STEP, 5);
	EXPECT_EQ(stepper.advance(0.25), 5);	// 12.5 steps worth
}

TEST(FixedStepper, BeyondTheLimitTimeIsDropped)
{
	// 12 whole steps + half a step: 5 run, 7 are dropped, the half step is kept.
	FixedStepper stepper(EXACT, 5);
	EXPECT_EQ(stepper.advance(12.5 * EXACT), 5);
	EXPECT_NEAR(stepper.droppedTime(), 7 * EXACT, EPS);
	EXPECT_NEAR(stepper.accumulator(), 0.5 * EXACT, EPS);
	EXPECT_NEAR(stepper.alpha(), 0.5, 1e-6);
}

TEST(FixedStepper, ExactlyTheLimitDropsNothing)
{
	FixedStepper stepper(EXACT, 5);
	EXPECT_EQ(stepper.advance(5 * EXACT), 5);
	EXPECT_DOUBLE_EQ(stepper.droppedTime(), 0.0);
}

TEST(FixedStepper, DroppedTimeIsOnlyForTheLastAdvance)
{
	FixedStepper stepper(STEP, 5);
	stepper.advance(1.0);
	EXPECT_GT(stepper.droppedTime(), 0.0);
	stepper.advance(STEP);
	EXPECT_DOUBLE_EQ(stepper.droppedTime(), 0.0);
}

TEST(FixedStepper, AfterASlowFrameTheNextOnesAreNormal)
{
	// Without the limit, a 2-second hitch would run 100 steps over the next frames.
	FixedStepper stepper(STEP, 5);
	EXPECT_EQ(stepper.advance(2.0), 5);
	EXPECT_LE(stepper.advance(STEP), 1);
	EXPECT_LE(stepper.advance(STEP), 2);
}

TEST(FixedStepper, LimitOfOne)
{
	FixedStepper stepper(STEP, 1);
	EXPECT_EQ(stepper.advance(0.1), 1);
	EXPECT_LT(stepper.accumulator(), STEP);
}

// =============================================================================================
// reset
// =============================================================================================

TEST(FixedStepper, ResetEmptiesTheAccumulator)
{
	FixedStepper stepper(STEP, 5);
	stepper.advance(0.015);
	stepper.advance(1.0);
	stepper.reset();
	EXPECT_DOUBLE_EQ(stepper.accumulator(), 0.0);
	EXPECT_DOUBLE_EQ(stepper.alpha(), 0.0);
	EXPECT_DOUBLE_EQ(stepper.droppedTime(), 0.0);
	EXPECT_EQ(stepper.advance(0.019), 0);
}
