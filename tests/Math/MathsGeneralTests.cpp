#include <gtest/gtest.h>

#include <numbers>
#include <type_traits>

#include "Math/MathsGeneral.h"
#include "Math/Matrix.h"

// Tests for the angle conversions of MathsGeneral.h (ADR-0007, section 6, and ADR-0008,
// Consequences): every angle in the API is in radians, and only the caller converts.

namespace {
	using lattice::math::nearlyEqual;
	using lattice::math::toDegrees;
	using lattice::math::toRadians;

	constexpr float pi = std::numbers::pi_v<float>;
	constexpr double piD = std::numbers::pi_v<double>;

	// Same rule as nearlyEqual: the conversions only make sense on floating-point values.
	// toRadians(90) on an int would have to return an int, so 1 radian at best.
	template<typename T>
	concept HasToRadians = requires(T v) { toRadians(v); };
	template<typename T>
	concept HasToDegrees = requires(T v) { toDegrees(v); };
}

// ---------------------------------------------------------------------------------------------
// Compile-time properties
// ---------------------------------------------------------------------------------------------

TEST(MathAngles, ConversionsAreConstexpr)
{
	static_assert(nearlyEqual(toRadians(180.0f), pi));
	static_assert(nearlyEqual(toDegrees(pi), 180.0f));
	static_assert(nearlyEqual(toRadians(180.0), piD));
	static_assert(nearlyEqual(toDegrees(piD), 180.0));
}

TEST(MathAngles, ConversionsAreNoexcept)
{
	static_assert(noexcept(toRadians(1.0f)));
	static_assert(noexcept(toDegrees(1.0f)));
	static_assert(noexcept(toRadians(1.0)));
	static_assert(noexcept(toDegrees(1.0)));
}

TEST(MathAngles, ConversionsKeepTheArgumentType)
{
	static_assert(std::is_same_v<decltype(toRadians(1.0f)), float>);
	static_assert(std::is_same_v<decltype(toDegrees(1.0f)), float>);
	static_assert(std::is_same_v<decltype(toRadians(1.0)), double>);
	static_assert(std::is_same_v<decltype(toDegrees(1.0)), double>);
}

TEST(MathAngles, ConversionsRejectIntegers)
{
	static_assert(HasToRadians<float> && HasToRadians<double>);
	static_assert(HasToDegrees<float> && HasToDegrees<double>);
	static_assert(!HasToRadians<int>);
	static_assert(!HasToDegrees<int>);
}

// ---------------------------------------------------------------------------------------------
// toRadians
// ---------------------------------------------------------------------------------------------

TEST(MathAngles, ToRadiansOfZeroIsZero)
{
	EXPECT_EQ(toRadians(0.0f), 0.0f);
	EXPECT_EQ(toRadians(0.0), 0.0);
}

TEST(MathAngles, ToRadiansOfCommonAngles)
{
	EXPECT_NEAR(toRadians(30.0f), pi / 6.0f, 1e-6f);
	EXPECT_NEAR(toRadians(45.0f), pi / 4.0f, 1e-6f);
	EXPECT_NEAR(toRadians(90.0f), pi / 2.0f, 1e-6f);
	EXPECT_NEAR(toRadians(180.0f), pi, 1e-6f);
	EXPECT_NEAR(toRadians(360.0f), 2.0f * pi, 1e-6f);
}

TEST(MathAngles, ToRadiansKeepsTheSign)
{
	EXPECT_NEAR(toRadians(-90.0f), -pi / 2.0f, 1e-6f);
	EXPECT_NEAR(toRadians(-180.0), -piD, 1e-12);
}

TEST(MathAngles, ToRadiansDoesNotWrap)
{
	// 720 degrees stays 4 pi: wrapping is the caller's choice, not the conversion's.
	EXPECT_NEAR(toRadians(720.0f), 4.0f * pi, 1e-5f);
}

TEST(MathAngles, ToRadiansInDoubleIsPrecise)
{
	EXPECT_NEAR(toRadians(1.0), piD / 180.0, 1e-15);
	EXPECT_NEAR(toRadians(90.0), piD / 2.0, 1e-15);
}

// ---------------------------------------------------------------------------------------------
// toDegrees
// ---------------------------------------------------------------------------------------------

TEST(MathAngles, ToDegreesOfZeroIsZero)
{
	EXPECT_EQ(toDegrees(0.0f), 0.0f);
	EXPECT_EQ(toDegrees(0.0), 0.0);
}

TEST(MathAngles, ToDegreesOfCommonAngles)
{
	EXPECT_NEAR(toDegrees(pi / 6.0f), 30.0f, 1e-4f);
	EXPECT_NEAR(toDegrees(pi / 4.0f), 45.0f, 1e-4f);
	EXPECT_NEAR(toDegrees(pi / 2.0f), 90.0f, 1e-4f);
	EXPECT_NEAR(toDegrees(pi), 180.0f, 1e-4f);
	EXPECT_NEAR(toDegrees(2.0f * pi), 360.0f, 1e-4f);
}

TEST(MathAngles, ToDegreesOfOneRadian)
{
	EXPECT_NEAR(toDegrees(1.0), 180.0 / piD, 1e-12);
}

TEST(MathAngles, ToDegreesKeepsTheSign)
{
	EXPECT_NEAR(toDegrees(-pi / 2.0f), -90.0f, 1e-4f);
	EXPECT_NEAR(toDegrees(-piD), -180.0, 1e-12);
}

// ---------------------------------------------------------------------------------------------
// Round trips and use with the matrices
// ---------------------------------------------------------------------------------------------

TEST(MathAngles, RoundTripDegreesRadiansDegrees)
{
	for (float degrees = -720.0f; degrees <= 720.0f; degrees += 7.5f)
	{
		EXPECT_NEAR(toDegrees(toRadians(degrees)), degrees, 1e-3f) << "degrees = " << degrees;
	}
}

TEST(MathAngles, RoundTripRadiansDegreesRadians)
{
	for (double radians = -10.0; radians <= 10.0; radians += 0.25)
	{
		EXPECT_NEAR(toRadians(toDegrees(radians)), radians, 1e-12) << "radians = " << radians;
	}
}

TEST(MathAngles, ToRadiansFeedsTheRotationFactories)
{
	using lattice::math::Mat3;

	// The intended use: the caller converts, the factory only takes radians.
	const Mat3 fromDegrees = Mat3::rotationY(toRadians(90.0f));
	const Mat3 fromRadians = Mat3::rotationY(pi / 2.0f);
	EXPECT_TRUE(fromDegrees.nearlyEqual(fromRadians));
}
