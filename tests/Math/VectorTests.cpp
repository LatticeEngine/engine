#include <gtest/gtest.h>

#include <cmath>
#include <format>
#include <sstream>
#include <type_traits>

#include "Math/Vector.h"

namespace {
	using lattice::math::Vec2;
	using lattice::math::Vec2i;
	using lattice::math::Vec3;
	using lattice::math::Vec3i;
	using lattice::math::Vec4;
}

// ---- Compile-time checks ------------------------------------------------------
// If one of these is wrong, the tests don't even build.

static_assert(sizeof(Vec2) == 2 * sizeof(float));
static_assert(sizeof(Vec3) == 3 * sizeof(float));
static_assert(sizeof(Vec4) == 4 * sizeof(float));
static_assert(std::is_trivially_copyable_v<Vec3>);

// The operations are constexpr.
static_assert(Vec3(1, 2, 3) + Vec3(4, 5, 6) == Vec3(5, 7, 9));
static_assert(Vec3(1, 2, 3).dotProduct(Vec3(4, 5, 6)) == 32.0f);
static_assert(Vec3(3, 4, 0).squaredLength() == 25.0f);
static_assert(Vec3(1, 0, 0).crossProduct(Vec3(0, 1, 0)) == Vec3(0, 0, 1));

// No implicit conversions: from a scalar, or between scalar types.
static_assert(!std::is_convertible_v<float, Vec3>);
static_assert(!std::is_convertible_v<Vec3i, Vec3>);
static_assert(std::is_constructible_v<Vec3, Vec3i>);

// ---- Construction ----------------------------------------------------------

TEST(Vec, DefaultConstructionIsZero)
{
	Vec3 v;

	EXPECT_EQ(v, Vec3::ZERO);
	EXPECT_EQ(Vec4().w, 0.0f);
}

TEST(Vec, ConstructsFromComponents)
{
	Vec3 v(1, 2, 3);

	EXPECT_EQ(v.x, 1);
	EXPECT_EQ(v.y, 2);
	EXPECT_EQ(v.z, 3);
}

TEST(Vec, ConstructsFromAScalar)
{
	EXPECT_EQ(Vec3(1.0f), Vec3::UNIT_SCALE);
	EXPECT_EQ(Vec2i(7), Vec2i(7, 7));
}

TEST(Vec, ConvertsExplicitlyBetweenScalarTypes)
{
	Vec2i windowSize(1280, 720);
	Vec2 size(windowSize);

	EXPECT_EQ(size, Vec2(1280.0f, 720.0f));
}

TEST(Vec, Vec4FromVec3AndW)
{
	Vec4 point(Vec3(1, 2, 3), 1.0f);

	EXPECT_EQ(point, Vec4(1, 2, 3, 1));
	EXPECT_EQ(point.xyz(), Vec3(1, 2, 3));
	EXPECT_EQ(point.xyz().xy(), Vec2(1, 2));
}

TEST(Vec, IndexedAccessMatchesNamedMembers)
{
	Vec4 v(1, 2, 3, 4);
	v[2] = 30;

	EXPECT_EQ(v[0], v.x);
	EXPECT_EQ(v[1], v.y);
	EXPECT_EQ(v.z, 30.0f);
	EXPECT_EQ(v[3], v.w);
}

TEST(Vec, IntVectorsHaveNamedMembers)
{
	Vec2i v(800, 600);

	EXPECT_EQ(v.x, 800);
	EXPECT_EQ(v.y, 600);
}

// ---- Constants (left-handed, Y up: ADR-0007) -----------------------------------

TEST(Vec, UnitConstants)
{
	EXPECT_EQ(Vec3::UNIT_X, Vec3(1, 0, 0));
	EXPECT_EQ(Vec3::UNIT_Y, Vec3(0, 1, 0));
	EXPECT_EQ(Vec3::UNIT_Z, Vec3(0, 0, 1));
	EXPECT_EQ(Vec3::NEGATIVE_UNIT_Z, -Vec3::UNIT_Z);
	EXPECT_EQ(Vec2::NEGATIVE_UNIT_Y, Vec2(0, -1));
	EXPECT_EQ(Vec4::ZERO, Vec4(0, 0, 0, 0));
	EXPECT_EQ(Vec3i::UNIT_SCALE, Vec3i(1, 1, 1));
}

// ---- Comparison ----------------------------------------------------------------

TEST(Vec, EqualityIsExact)
{
	EXPECT_EQ(Vec3(1, 2, 3), Vec3(1, 2, 3));
	EXPECT_NE(Vec3(1, 2, 3), Vec3(1, 2, 3.0001f));
}

TEST(Vec, NearlyEqualToleratesRoundingErrors)
{
	Vec3 a(0.1f, 0.2f, 0.3f);
	Vec3 b = a * 3.0f / 3.0f;

	EXPECT_TRUE(a.nearlyEqual(b));
	EXPECT_FALSE(a.nearlyEqual(a + Vec3(0.1f, 0, 0)));
	EXPECT_TRUE(a.nearlyEqual(a + Vec3(0.1f, 0, 0), 0.2f));
}

// ---- Dot product -----------------------------------------------------------

TEST(Vec, DotOfKnownVectors)
{
	// 1*4 + 2*5 + 3*6 = 32
	EXPECT_FLOAT_EQ(Vec3(1, 2, 3).dotProduct(Vec3(4, 5, 6)), 32.0f);
	EXPECT_FLOAT_EQ(Vec2(1, 2).dotProduct(Vec2(3, 4)), 11.0f);
	EXPECT_FLOAT_EQ(Vec4(1, 2, 3, 4).dotProduct(Vec4(1, 1, 1, 1)), 10.0f);
}

TEST(Vec, DotOfPerpendicularVectorsIsZero)
{
	EXPECT_FLOAT_EQ(Vec3::UNIT_X.dotProduct(Vec3::UNIT_Y), 0.0f);
	EXPECT_FLOAT_EQ(Vec3::UNIT_X.dotProduct(Vec3::UNIT_Z), 0.0f);
}

TEST(Vec, DotIsCommutative)
{
	Vec3 a(1, -2, 3);
	Vec3 b(4, 5, -6);

	EXPECT_FLOAT_EQ(a.dotProduct(b), b.dotProduct(a));
}

// ---- Cross product (left-handed: ADR-0007) ---------------------------------------

TEST(Vec, CrossOfXAndYIsForward)
{
	EXPECT_EQ(Vec3::UNIT_X.crossProduct(Vec3::UNIT_Y), Vec3::UNIT_Z);
	EXPECT_EQ(Vec3::UNIT_Y.crossProduct(Vec3::UNIT_Z), Vec3::UNIT_X);
	EXPECT_EQ(Vec3::UNIT_Z.crossProduct(Vec3::UNIT_X), Vec3::UNIT_Y);
}

TEST(Vec, CrossIsAntiCommutative)
{
	Vec3 a(1, -2, 3);
	Vec3 b(4, 5, -6);

	EXPECT_EQ(a.crossProduct(b), -b.crossProduct(a));
}

TEST(Vec, CrossIsPerpendicularToBothOperands)
{
	Vec3 a(1, -2, 3);
	Vec3 b(4, 5, -6);
	Vec3 c = a.crossProduct(b);

	EXPECT_FLOAT_EQ(c.dotProduct(a), 0.0f);
	EXPECT_FLOAT_EQ(c.dotProduct(b), 0.0f);
}

// ---- Length and distance ----------------------------------------------------------

TEST(Vec, LengthOfAKnownVector)
{
	Vec3 v(3, 4, 0);

	EXPECT_FLOAT_EQ(v.squaredLength(), 25.0f);
	EXPECT_FLOAT_EQ(v.length(), 5.0f);
}

TEST(Vec, LengthOfZeroIsZero)
{
	EXPECT_FLOAT_EQ(Vec3::ZERO.length(), 0.0f);
}

TEST(Vec, LengthIgnoresSigns)
{
	Vec3 v(1.0f, -2.0f, 3.0f);

	EXPECT_FLOAT_EQ(v.length(), (-v).length());
}

TEST(Vec, LengthOfAnIntVectorIsADouble)
{
	Vec3i v(1, 1, 0);

	static_assert(std::is_same_v<decltype(v.length()), double>);
	EXPECT_DOUBLE_EQ(v.length(), std::sqrt(2.0));
}

TEST(Vec, Distance)
{
	Vec2 a(1, 1);
	Vec2 b(4, 5);

	EXPECT_FLOAT_EQ(a.squaredDistance(b), 25.0f);
	EXPECT_FLOAT_EQ(a.distance(b), 5.0f);
	EXPECT_FLOAT_EQ(b.distance(a), 5.0f);
}

// ---- Normalisation ----------------------------------------------------------------
// normalise() of a zero vector is caught by a LATTICE_ASSERT in Debug (debug break):
// not tested here, it would stop the test run.

TEST(Vec, NormaliseReturnsThePreviousLength)
{
	Vec3 v(3, 4, 0);
	float previous = v.normalise();

	EXPECT_FLOAT_EQ(previous, 5.0f);
	EXPECT_TRUE(v.nearlyEqual(Vec3(0.6f, 0.8f, 0)));
	EXPECT_FLOAT_EQ(v.length(), 1.0f);
}

TEST(Vec, NormalisedCopyLeavesTheOriginalUnchanged)
{
	Vec3 v(0, 0, 5);
	Vec3 n = v.normalisedCopy();

	EXPECT_EQ(v, Vec3(0, 0, 5));
	EXPECT_EQ(n, Vec3::UNIT_Z);
}

TEST(Vec, SafeNormalisedCopyUsesTheFallbackForZero)
{
	EXPECT_EQ(Vec3::ZERO.safeNormalisedCopy(Vec3::UNIT_Z), Vec3::UNIT_Z);
	EXPECT_EQ(Vec3(2, 0, 0).safeNormalisedCopy(Vec3::UNIT_Z), Vec3::UNIT_X);
}

// ---- Operators -------------------------------------------------------------

TEST(Vec, AddsAndSubtractsComponentWise)
{
	EXPECT_EQ(Vec3(1, 2, 3) + Vec3(4, 5, 6), Vec3(5, 7, 9));
	EXPECT_EQ(Vec3(1, 2, 3) - Vec3(4, 5, 6), Vec3(-3, -3, -3));
}

TEST(Vec, MultipliesAndDividesComponentWise)
{
	// As in GLSL and HLSL: v * w is not the dot product.
	EXPECT_EQ(Vec3(1, 2, 3) * Vec3(4, 5, 6), Vec3(4, 10, 18));
	EXPECT_EQ(Vec3(4, 10, 18) / Vec3(4, 5, 6), Vec3(1, 2, 3));
}

TEST(Vec, ScalarWorksOnBothSides)
{
	Vec3 v(1, -2, 3);

	EXPECT_EQ(v * 2.0f, Vec3(2, -4, 6));
	EXPECT_EQ(2.0f * v, Vec3(2, -4, 6));
}

TEST(Vec, DividesByAScalar)
{
	EXPECT_EQ(Vec3(4, 6, 8) / 2, Vec3(2, 3, 4));
}

TEST(Vec, OperatorsWorkOnConstVectors)
{
	const Vec3 a(1, 2, 3);
	const Vec3 b(4, 5, 6);

	EXPECT_EQ(a + b, Vec3(5, 7, 9));
	EXPECT_EQ(-a, Vec3(-1, -2, -3));
	EXPECT_EQ(+a, a);
}

TEST(Vec, CompoundAssignmentsReturnTheVector)
{
	Vec2 v(1, 2);
	(v += Vec2(1, 1)) *= 2.0f;

	EXPECT_EQ(v, Vec2(4, 6));
}

TEST(Vec, FloatDivisionByZeroFollowsIEEE)
{
	// No check for floats: the result is infinite, as on the GPU.
	// volatile: otherwise MSVC sees the constant 0 once inlined (warning C4723, an error with /WX).
	volatile float zero = 0.0f;
	Vec2 v = Vec2(1, -1) / zero;

	EXPECT_TRUE(std::isinf(v.x) && v.x > 0);
	EXPECT_TRUE(std::isinf(v.y) && v.y < 0);
}

// ---- Edge cases --------------------------------------------------------------

TEST(Vec, OppositeVectorsAddUpToZero)
{
	// Mixed signs: catches sign mistakes in the operators.
	EXPECT_EQ(Vec3(-1, 2, -3) + Vec3(1, -2, 3), Vec3::ZERO);
}

TEST(Vec, AddingAVectorToItselfDoublesIt)
{
	// Aliasing: the operand is the object being modified.
	Vec3 v(1, -2, 3);
	v += v;

	EXPECT_EQ(v, Vec3(2, -4, 6));
}

TEST(Vec, SubtractingAVectorFromItselfGivesZero)
{
	Vec3 v(1, -2, 3);
	v -= v;

	EXPECT_EQ(v, Vec3::ZERO);
}

TEST(Vec, MultiplyingByZeroGivesZero)
{
	EXPECT_EQ(Vec3(1, -2, 3) * 0.0f, Vec3::ZERO);
}

TEST(Vec, MultiplyingOrDividingByOneChangesNothing)
{
	Vec3 v(1, -2, 3);

	EXPECT_EQ(v * 1.0f, v);
	EXPECT_EQ(v / 1.0f, v);
}

TEST(Vec, IntDivisionTruncates)
{
	// Not a bug, but a behaviour worth documenting: 7 / 2 == 3 with integers.
	EXPECT_EQ(Vec3i(7, 8, 9) / 2, Vec3i(3, 4, 4));
}

// ---- Printing ------------------------------------------------------------------

TEST(Vec, PrintsToAStream)
{
	std::ostringstream os;
	os << Vec3(1, 2, 3);

	EXPECT_EQ(os.str(), "Vec3(1, 2, 3)");
}

TEST(Vec, Formats)
{
	EXPECT_EQ(std::format("{}", Vec2i(800, 600)), "Vec2(800, 600)");
	EXPECT_EQ(std::format("{:.1f}", Vec3(1, 2, 3)), "Vec3(1.0, 2.0, 3.0)");
}

// ---- Floating-point limits ---------------------------------------------------
// Known, accepted limit (see ADR-0007, Consequences): length() is computed as
// sqrt(dot(v, v)) for performance. Squaring the components overflows a float
// above about 1e19 and underflows it below about 1e-19, long before the length
// itself would. These tests pin that behaviour down: if length() is ever changed
// (e.g. to std::hypot), they will fail and force the decision to be revisited.

TEST(Vec, LengthOverflowsForVeryLargeVectors)
{
	// 1e20 fits in a float, but 1e20 * 1e20 = 1e40 does not (max is about 3.4e38):
	// squaredLength() becomes infinite, and so does length().
	Vec3 v(1e20f, 0, 0);

	EXPECT_TRUE(std::isinf(v.squaredLength()));
	EXPECT_TRUE(std::isinf(v.length()));
}

TEST(Vec, LengthUnderflowsForVerySmallVectors)
{
	// 1e-30 fits in a float, but 1e-30 * 1e-30 = 1e-60 is too small and becomes 0:
	// length() returns 0 for a vector that is not zero.
	Vec3 v(1e-30f, 0, 0);

	EXPECT_EQ(v.squaredLength(), 0.0f);
	EXPECT_EQ(v.length(), 0.0f);
}
