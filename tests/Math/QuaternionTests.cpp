#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <format>
#include <numbers>
#include <sstream>
#include <type_traits>

#include "Math/Matrix.h"
#include "Math/Quaternion.h"

// Tests written step by step, following ADR-0008, section 7. Each section matches a step of
// the implementation; new sections are added as the quaternion type grows.
//
// Step 1: storage, construction, comparisons, the vector-like members (dotProduct, length,
// normalise...), conjugate, inverse, negation, sameRotation, printing.
// Step 2: fromAxisAngle, the Hamilton product q1 * q2 (and *=), rotating a vector q * v.
// Step 3: toRotationMatrix, fromRotationMatrix, toAxisAngle, fromEuler.
// Step 4: slerp and nlerp.

namespace {
	using lattice::math::Mat3;
	using lattice::math::Mat4;
	using lattice::math::Quat;
	using lattice::math::Quatd;
	using lattice::math::Vec3;
	using lattice::math::Vec3d;

	constexpr float pi = std::numbers::pi_v<float>;

	// Four different values, so that any mix-up between components shows.
	constexpr Quat distinct()
	{
		return Quat(1, 2, 3, 4);
	}
}

// ---------------------------------------------------------------------------------------------
// Storage (ADR-0008, sections 1 and 7)
// ---------------------------------------------------------------------------------------------

// Same layout as a float4 on the GPU: four scalars, nothing else.
static_assert(sizeof(Quat) == 4 * sizeof(float));
static_assert(sizeof(Quatd) == 4 * sizeof(double));
static_assert(std::is_trivially_copyable_v<Quat>);
static_assert(std::is_standard_layout_v<Quat>);
static_assert(std::is_same_v<decltype(Quat::x), float>);
static_assert(std::is_same_v<decltype(Quatd::w), double>);

TEST(QuatStorage, MemoryOrderIsXYZW)
{
	const Quat q = distinct();
	float raw[4] = {};
	std::memcpy(raw, &q, sizeof(q));

	EXPECT_EQ(raw[0], 1.0f);	// x
	EXPECT_EQ(raw[1], 2.0f);	// y
	EXPECT_EQ(raw[2], 3.0f);	// z
	EXPECT_EQ(raw[3], 4.0f);	// w, last
}

// ---------------------------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------------------------

static_assert(Quat().w == 1.0f);
static_assert(Quat(1, 2, 3, 4).x == 1.0f);

TEST(QuatConstruction, ConstructorTakesXYZWInThatOrder)
{
	const Quat q(1, 2, 3, 4);

	EXPECT_EQ(q.x, 1.0f);
	EXPECT_EQ(q.y, 2.0f);
	EXPECT_EQ(q.z, 3.0f);
	EXPECT_EQ(q.w, 4.0f);
}

TEST(QuatConstruction, DefaultIsTheIdentity)
{
	const Quat q;

	EXPECT_EQ(q.x, 0.0f);
	EXPECT_EQ(q.y, 0.0f);
	EXPECT_EQ(q.z, 0.0f);
	EXPECT_EQ(q.w, 1.0f);
}

TEST(QuatConstruction, IdentityConstant)
{
	EXPECT_EQ(Quat::IDENTITY, Quat(0, 0, 0, 1));
	EXPECT_EQ(Quatd::IDENTITY, Quatd(0, 0, 0, 1));
	EXPECT_EQ(Quat(), Quat::IDENTITY);
}

TEST(QuatConstruction, NoImplicitConversionFromAScalar)
{
	static_assert(!std::is_convertible_v<float, Quat>);
}

// ---------------------------------------------------------------------------------------------
// Comparisons
// ---------------------------------------------------------------------------------------------

static_assert(Quat(1, 2, 3, 4) == Quat(1, 2, 3, 4));
static_assert(Quat(1, 2, 3, 4) != Quat(1, 2, 3, 5));

TEST(QuatCompare, EqualityIsExactAndChecksEveryComponent)
{
	EXPECT_TRUE(distinct() == Quat(1, 2, 3, 4));
	EXPECT_FALSE(distinct() == Quat(9, 2, 3, 4));
	EXPECT_FALSE(distinct() == Quat(1, 9, 3, 4));
	EXPECT_FALSE(distinct() == Quat(1, 2, 9, 4));
	EXPECT_FALSE(distinct() == Quat(1, 2, 3, 9));
	EXPECT_TRUE(distinct() != Quat(1, 2, 3, 9));
	EXPECT_FALSE(distinct() == Quat(1, 2, 3, 4.000001f));
}

TEST(QuatCompare, NearlyEqualWithDefaultEpsilon)
{
	EXPECT_TRUE(distinct().nearlyEqual(Quat(1, 2, 3, 4.000001f)));
	EXPECT_FALSE(distinct().nearlyEqual(Quat(1, 2, 3, 4.1f)));
	EXPECT_FALSE(distinct().nearlyEqual(Quat(1.1f, 2, 3, 4)));
}

TEST(QuatCompare, NearlyEqualWithCustomEpsilon)
{
	EXPECT_TRUE(distinct().nearlyEqual(Quat(1.05f, 2, 3, 4), 0.1f));
	EXPECT_FALSE(distinct().nearlyEqual(Quat(1.05f, 2, 3, 4), 0.01f));
}

// ---------------------------------------------------------------------------------------------
// Negation and double cover (ADR-0008, section 7)
// ---------------------------------------------------------------------------------------------

static_assert(-Quat(1, 2, 3, 4) == Quat(-1, -2, -3, -4));

TEST(QuatDoubleCover, NegationFlipsEveryComponent)
{
	EXPECT_EQ(-distinct(), Quat(-1, -2, -3, -4));
	EXPECT_EQ(-(-distinct()), distinct());
}

TEST(QuatDoubleCover, QAndMinusQAreDifferentQuaternions)
{
	// operator== compares components: q and -q differ, even though they are the same rotation.
	const Quat q = distinct().normalisedCopy();
	EXPECT_FALSE(q == -q);
	EXPECT_FALSE(q.nearlyEqual(-q));
}

TEST(QuatDoubleCover, QAndMinusQAreTheSameRotation)
{
	const Quat q = distinct().normalisedCopy();
	EXPECT_TRUE(q.sameRotation(-q));
	EXPECT_TRUE((-q).sameRotation(q));
	EXPECT_TRUE(q.sameRotation(q));
	EXPECT_TRUE(Quat::IDENTITY.sameRotation(Quat(0, 0, 0, -1)));
}

TEST(QuatDoubleCover, DifferentRotationsAreNotTheSame)
{
	const Quat q = distinct().normalisedCopy();
	EXPECT_FALSE(q.sameRotation(Quat::IDENTITY));
	EXPECT_FALSE(Quat::IDENTITY.sameRotation(Quat(1, 0, 0, 0)));
}

TEST(QuatDoubleCover, SameRotationWithCustomEpsilon)
{
	// Nearly the identity: |dot| = cos-ish of a small angle, just under 1.
	const Quat almost = Quat(0.01f, 0, 0, 1).normalisedCopy();
	EXPECT_FALSE(Quat::IDENTITY.sameRotation(almost, 1e-6f));
	EXPECT_TRUE(Quat::IDENTITY.sameRotation(almost, 1e-3f));
	EXPECT_TRUE(Quat::IDENTITY.sameRotation(-almost, 1e-3f));
}

// ---------------------------------------------------------------------------------------------
// Vector-like members, named as for Vec
// ---------------------------------------------------------------------------------------------

static_assert(Quat(1, 2, 3, 4).dotProduct(Quat(5, 6, 7, 8)) == 70.0f);
static_assert(Quat(1, 2, 3, 4).squaredLength() == 30.0f);

TEST(QuatVectorLike, DotProduct)
{
	EXPECT_EQ(distinct().dotProduct(Quat(5, 6, 7, 8)), 70.0f);	// 5 + 12 + 21 + 32
	EXPECT_EQ(Quat::IDENTITY.dotProduct(Quat::IDENTITY), 1.0f);
	EXPECT_EQ(Quat(1, 0, 0, 0).dotProduct(Quat(0, 1, 0, 0)), 0.0f);
}

TEST(QuatVectorLike, SquaredLengthAndLength)
{
	EXPECT_EQ(distinct().squaredLength(), 30.0f);
	EXPECT_FLOAT_EQ(distinct().length(), std::sqrt(30.0f));
	EXPECT_EQ(Quat(0, 0, 3, 4).length(), 5.0f);
	EXPECT_EQ(Quat::IDENTITY.length(), 1.0f);
}

TEST(QuatVectorLike, NormaliseWorksInPlaceAndReturnsThePreviousLength)
{
	Quat q(0, 0, 3, 4);
	const float previous = q.normalise();

	EXPECT_EQ(previous, 5.0f);
	EXPECT_TRUE(q.nearlyEqual(Quat(0, 0, 0.6f, 0.8f)));
	EXPECT_NEAR(q.length(), 1.0f, 1e-6f);
}

TEST(QuatVectorLike, NormalisedCopyLeavesTheOriginalAlone)
{
	const Quat q(0, 0, 3, 4);
	const Quat n = q.normalisedCopy();

	EXPECT_EQ(q, Quat(0, 0, 3, 4));
	EXPECT_TRUE(n.nearlyEqual(Quat(0, 0, 0.6f, 0.8f)));
}

TEST(QuatVectorLike, NormalisedCopyInDouble)
{
	const Quatd n = Quatd(1, 2, 3, 4).normalisedCopy();
	EXPECT_NEAR(n.length(), 1.0, 1e-12);
	EXPECT_NEAR(n.w, 4.0 / std::sqrt(30.0), 1e-12);
}

// ---------------------------------------------------------------------------------------------
// Conjugate and inverse
// ---------------------------------------------------------------------------------------------

static_assert(Quat(1, 2, 3, 4).conjugate() == Quat(-1, -2, -3, 4));

TEST(QuatInverse, ConjugateNegatesTheVectorPartOnly)
{
	EXPECT_EQ(distinct().conjugate(), Quat(-1, -2, -3, 4));
	EXPECT_EQ(distinct().conjugate().conjugate(), distinct());
	EXPECT_EQ(Quat::IDENTITY.conjugate(), Quat::IDENTITY);
}

TEST(QuatInverse, InverseOfAUnitQuaternionIsItsConjugate)
{
	const Quat q = distinct().normalisedCopy();
	EXPECT_TRUE(q.inverse().nearlyEqual(q.conjugate()));
}

TEST(QuatInverse, InverseOfANonUnitQuaternionDividesBySquaredLength)
{
	// conjugate / squaredLength = (-1, -2, -3, 4) / 30
	const Quat expected(-1.0f / 30.0f, -2.0f / 30.0f, -3.0f / 30.0f, 4.0f / 30.0f);
	EXPECT_TRUE(distinct().inverse().nearlyEqual(expected));
}

TEST(QuatInverse, InverseOfIdentityIsIdentity)
{
	EXPECT_EQ(Quat::IDENTITY.inverse(), Quat::IDENTITY);
}

TEST(QuatInverse, InverseTwiceGivesBackTheOriginal)
{
	EXPECT_TRUE(distinct().inverse().inverse().nearlyEqual(distinct()));
}

TEST(QuatInverse, InverseLeavesTheOriginalAlone)
{
	const Quat q = distinct();
	[[maybe_unused]] const Quat inv = q.inverse();
	EXPECT_EQ(q, distinct());
}

// ---------------------------------------------------------------------------------------------
// Printing (ADR-0008, section 9)
// ---------------------------------------------------------------------------------------------

TEST(QuatPrint, StreamPrintsXYZWInOrder)
{
	std::ostringstream out;
	out << distinct();
	EXPECT_EQ(out.str(), "Quat(1, 2, 3, 4)");
}

TEST(QuatPrint, FormatPrintsXYZWInOrder)
{
	EXPECT_EQ(std::format("{}", distinct()), "Quat(1, 2, 3, 4)");
	EXPECT_EQ(std::format("{}", Quat::IDENTITY), "Quat(0, 0, 0, 1)");
}

TEST(QuatPrint, FormatSpecAppliesToEachComponent)
{
	EXPECT_EQ(std::format("{:.2f}", Quat(0.5f, 0.25f, 0, 1)), "Quat(0.50, 0.25, 0.00, 1.00)");
}

// =============================================================================================
// Step 2: fromAxisAngle, Hamilton product, q * v
// =============================================================================================

namespace {
	// A few rotations used by the step 2 tests: unit axes not aligned with X, Y or Z,
	// and angles that are not multiples of pi / 2.
	Quat someRotationA()
	{
		return Quat::fromAxisAngle(Vec3(1, 2, 3).normalisedCopy(), 0.7f);
	}

	Quat someRotationB()
	{
		return Quat::fromAxisAngle(Vec3(-2, 1, 0.5f).normalisedCopy(), -1.9f);
	}

	::testing::AssertionResult vecNear(const Vec3& actual, const Vec3& expected, float epsilon = 1e-5f)
	{
		if (actual.nearlyEqual(expected, epsilon))
			return ::testing::AssertionSuccess();
		return ::testing::AssertionFailure() << actual << " is not near " << expected;
	}

	::testing::AssertionResult quatNear(const Quat& actual, const Quat& expected, float epsilon = 1e-5f)
	{
		if (actual.nearlyEqual(expected, epsilon))
			return ::testing::AssertionSuccess();
		return ::testing::AssertionFailure() << actual << " is not near " << expected;
	}
}

// ---------------------------------------------------------------------------------------------
// fromAxisAngle: (axis * sin(a / 2), cos(a / 2))
// ---------------------------------------------------------------------------------------------

static_assert(std::is_same_v<decltype(Quat::fromAxisAngle(Vec3::UNIT_Y, 1.0f)), Quat>);
static_assert(std::is_same_v<decltype(Quatd::fromAxisAngle(Vec3d::UNIT_Y, 1.0)), Quatd>);

TEST(QuatFromAxisAngle, ZeroAngleIsTheIdentityWhateverTheAxis)
{
	EXPECT_TRUE(quatNear(Quat::fromAxisAngle(Vec3::UNIT_X, 0.0f), Quat::IDENTITY));
	EXPECT_TRUE(quatNear(Quat::fromAxisAngle(Vec3::UNIT_Y, 0.0f), Quat::IDENTITY));
	EXPECT_TRUE(quatNear(Quat::fromAxisAngle(Vec3(1, 2, 3).normalisedCopy(), 0.0f), Quat::IDENTITY));
}

TEST(QuatFromAxisAngle, ComponentsUseTheHalfAngle)
{
	// 90 degrees about Y: sin(45) on y, cos(45) on w.
	const float h = std::sqrt(0.5f);
	EXPECT_TRUE(quatNear(Quat::fromAxisAngle(Vec3::UNIT_Y, pi / 2), Quat(0, h, 0, h)));

	// 180 degrees about X: sin(90) = 1 on x, cos(90) = 0 on w.
	EXPECT_TRUE(quatNear(Quat::fromAxisAngle(Vec3::UNIT_X, pi), Quat(1, 0, 0, 0)));

	// 60 degrees about Z: sin(30) = 0.5, cos(30) = sqrt(3) / 2.
	EXPECT_TRUE(quatNear(Quat::fromAxisAngle(Vec3::UNIT_Z, pi / 3), Quat(0, 0, 0.5f, std::sqrt(3.0f) / 2)));
}

TEST(QuatFromAxisAngle, ComponentsFollowTheAxis)
{
	const Vec3 axis = Vec3(1, 2, 3).normalisedCopy();
	const Quat q = Quat::fromAxisAngle(axis, 0.7f);
	const float s = std::sin(0.35f);

	EXPECT_TRUE(quatNear(q, Quat(axis.x * s, axis.y * s, axis.z * s, std::cos(0.35f))));
}

TEST(QuatFromAxisAngle, ResultHasUnitLength)
{
	EXPECT_NEAR(someRotationA().length(), 1.0f, 1e-6f);
	EXPECT_NEAR(someRotationB().length(), 1.0f, 1e-6f);
	EXPECT_NEAR(Quat::fromAxisAngle(Vec3::UNIT_Z, 5.0f).length(), 1.0f, 1e-6f);
}

TEST(QuatFromAxisAngle, NegativeAngleGivesTheConjugate)
{
	const Vec3 axis = Vec3(1, 2, 3).normalisedCopy();
	EXPECT_TRUE(quatNear(Quat::fromAxisAngle(axis, -0.7f), Quat::fromAxisAngle(axis, 0.7f).conjugate()));
}

TEST(QuatFromAxisAngle, FullTurnIsMinusIdentity)
{
	// Double cover: 360 degrees gives w = cos(180) = -1, the same rotation as the identity.
	const Quat q = Quat::fromAxisAngle(Vec3::UNIT_Y, 2 * pi);
	EXPECT_TRUE(quatNear(q, Quat(0, 0, 0, -1)));
	EXPECT_TRUE(q.sameRotation(Quat::IDENTITY));
}

TEST(QuatFromAxisAngle, WorksInDouble)
{
	const double h = std::sqrt(0.5);
	const Quatd q = Quatd::fromAxisAngle(Vec3d::UNIT_Y, std::numbers::pi / 2);
	EXPECT_NEAR(q.y, h, 1e-12);
	EXPECT_NEAR(q.w, h, 1e-12);
}

// ---------------------------------------------------------------------------------------------
// Hamilton product q1 * q2
// ---------------------------------------------------------------------------------------------

// (v1, w1) * (v2, w2) = (w1 v2 + w2 v1 + v1 x v2, w1 w2 - v1 . v2)
static_assert(Quat(1, 2, 3, 4) * Quat(5, 6, 7, 8) == Quat(24, 48, 48, -6));

TEST(QuatProduct, HamiltonProductOfKnownValues)
{
	EXPECT_EQ(Quat(1, 2, 3, 4) * Quat(5, 6, 7, 8), Quat(24, 48, 48, -6));
}

TEST(QuatProduct, IsNotCommutative)
{
	// Only the cross product changes sign: (32, 32, 56) instead of (24, 48, 48).
	EXPECT_EQ(Quat(5, 6, 7, 8) * Quat(1, 2, 3, 4), Quat(32, 32, 56, -6));
}

TEST(QuatProduct, BasisUnitsFollowHamiltonsRules)
{
	const Quat i(1, 0, 0, 0);
	const Quat j(0, 1, 0, 0);
	const Quat k(0, 0, 1, 0);
	const Quat minusOne(0, 0, 0, -1);

	EXPECT_EQ(i * j, k);
	EXPECT_EQ(j * k, i);
	EXPECT_EQ(k * i, j);
	EXPECT_EQ(j * i, -k);
	EXPECT_EQ(i * i, minusOne);
	EXPECT_EQ(j * j, minusOne);
	EXPECT_EQ(k * k, minusOne);
}

TEST(QuatProduct, IdentityIsNeutral)
{
	const Quat q = someRotationA();
	EXPECT_TRUE(quatNear(Quat::IDENTITY * q, q));
	EXPECT_TRUE(quatNear(q * Quat::IDENTITY, q));
}

TEST(QuatProduct, IsAssociative)
{
	const Quat a = someRotationA();
	const Quat b = someRotationB();
	const Quat c = Quat::fromAxisAngle(Vec3::UNIT_X, 0.3f);
	EXPECT_TRUE(quatNear((a * b) * c, a * (b * c)));
}

TEST(QuatProduct, TimesConjugateIsIdentityForARotation)
{
	const Quat q = someRotationA();
	EXPECT_TRUE(quatNear(q * q.conjugate(), Quat::IDENTITY));
	EXPECT_TRUE(quatNear(q.conjugate() * q, Quat::IDENTITY));
}

TEST(QuatProduct, TimesInverseIsIdentityEvenWhenNotUnit)
{
	const Quat q(1, 2, 3, 4);
	EXPECT_TRUE(quatNear(q * q.inverse(), Quat::IDENTITY));
	EXPECT_TRUE(quatNear(q.inverse() * q, Quat::IDENTITY));
}

TEST(QuatProduct, ProductOfRotationsHasUnitLength)
{
	EXPECT_NEAR((someRotationA() * someRotationB()).length(), 1.0f, 1e-6f);
}

TEST(QuatProduct, SameAxisAddsTheAngles)
{
	const Quat q = Quat::fromAxisAngle(Vec3::UNIT_Y, 0.4f) * Quat::fromAxisAngle(Vec3::UNIT_Y, 0.9f);
	EXPECT_TRUE(quatNear(q, Quat::fromAxisAngle(Vec3::UNIT_Y, 1.3f)));
}

TEST(QuatProduct, CompoundAssignmentMatchesProduct)
{
	Quat q = someRotationA();
	Quat& ref = (q *= someRotationB());

	EXPECT_EQ(&ref, &q);
	EXPECT_TRUE(quatNear(q, someRotationA() * someRotationB()));
}

// ---------------------------------------------------------------------------------------------
// Rotating a vector: q * v
// ---------------------------------------------------------------------------------------------

static_assert(std::is_same_v<decltype(Quat() * Vec3()), Vec3>);
static_assert(std::is_same_v<decltype(Quatd() * Vec3d()), Vec3d>);

TEST(QuatRotateVector, IdentityLeavesTheVectorAlone)
{
	EXPECT_TRUE(vecNear(Quat::IDENTITY * Vec3(1, 2, 3), Vec3(1, 2, 3)));
}

TEST(QuatRotateVector, PositiveRotationAboutYTurnsForwardToTheRight)
{
	// ADR-0007, section 7: +90 degrees about +Y sends +Z (forward) to +X (right).
	const Quat q = Quat::fromAxisAngle(Vec3::UNIT_Y, pi / 2);
	EXPECT_TRUE(vecNear(q * Vec3::UNIT_Z, Vec3::UNIT_X));
	EXPECT_TRUE(vecNear(q * Vec3::UNIT_X, Vec3::NEGATIVE_UNIT_Z));
	EXPECT_TRUE(vecNear(q * Vec3::UNIT_Y, Vec3::UNIT_Y));
}

TEST(QuatRotateVector, PositiveRotationsAboutXAndZ)
{
	// Same direction as Mat3::rotationX and rotationZ.
	const Quat qx = Quat::fromAxisAngle(Vec3::UNIT_X, pi / 2);
	EXPECT_TRUE(vecNear(qx * Vec3::UNIT_Y, Vec3::UNIT_Z));
	EXPECT_TRUE(vecNear(qx * Vec3::UNIT_Z, Vec3::NEGATIVE_UNIT_Y));

	const Quat qz = Quat::fromAxisAngle(Vec3::UNIT_Z, pi / 2);
	EXPECT_TRUE(vecNear(qz * Vec3::UNIT_X, Vec3::UNIT_Y));
	EXPECT_TRUE(vecNear(qz * Vec3::UNIT_Y, Vec3::NEGATIVE_UNIT_X));
}

TEST(QuatRotateVector, MatchesRotationAxisMatrix)
{
	// Same direction of rotation as the matrices (ADR-0008, section 7).
	const Vec3 axes[] = { Vec3::UNIT_X, Vec3::UNIT_Y, Vec3::UNIT_Z,
		Vec3(1, 2, 3).normalisedCopy(), Vec3(-2, 1, 0.5f).normalisedCopy() };
	const float angles[] = { 0.3f, -1.1f, pi / 2, 2.5f, -3.0f };
	const Vec3 v(0.4f, -1.5f, 2.2f);

	for (const Vec3& axis : axes)
		for (float angle : angles)
			EXPECT_TRUE(vecNear(Quat::fromAxisAngle(axis, angle) * v, Mat3::rotationAxis(axis, angle) * v))
				<< "axis = " << axis << ", angle = " << angle;
}

TEST(QuatRotateVector, KeepsTheLength)
{
	const Vec3 v(0.4f, -1.5f, 2.2f);
	EXPECT_NEAR((someRotationA() * v).length(), v.length(), 1e-5f);
	EXPECT_NEAR((someRotationB() * v).length(), v.length(), 1e-5f);
}

TEST(QuatRotateVector, VectorOnTheAxisDoesNotMove)
{
	const Vec3 axis = Vec3(1, 2, 3).normalisedCopy();
	EXPECT_TRUE(vecNear(Quat::fromAxisAngle(axis, 1.2f) * (axis * 3.0f), axis * 3.0f));
}

TEST(QuatRotateVector, QAndMinusQRotateTheSameWay)
{
	const Quat q = someRotationA();
	const Vec3 v(0.4f, -1.5f, 2.2f);
	EXPECT_TRUE(vecNear(q * v, (-q) * v));
}

TEST(QuatRotateVector, ConjugateUndoesTheRotation)
{
	const Quat q = someRotationA();
	const Vec3 v(0.4f, -1.5f, 2.2f);
	EXPECT_TRUE(vecNear(q.conjugate() * (q * v), v));
}

TEST(QuatRotateVector, ProductAppliesTheRightOperandFirst)
{
	// Like the matrices: (a * b) * v == a * (b * v), b first.
	const Quat a = Quat::fromAxisAngle(Vec3::UNIT_Y, pi / 2);
	const Quat b = Quat::fromAxisAngle(Vec3::UNIT_X, pi / 2);

	// b sends +Y to +Z, then a sends +Z to +X.
	EXPECT_TRUE(vecNear((a * b) * Vec3::UNIT_Y, Vec3::UNIT_X));
	// The other order: a leaves +Y alone, then b sends +Y to +Z.
	EXPECT_TRUE(vecNear((b * a) * Vec3::UNIT_Y, Vec3::UNIT_Z));
}

TEST(QuatRotateVector, ProductComposesLikeTheMatrices)
{
	const Vec3 axisA = Vec3(1, 2, 3).normalisedCopy();
	const Vec3 axisB = Vec3(-2, 1, 0.5f).normalisedCopy();
	const Quat qa = Quat::fromAxisAngle(axisA, 0.7f);
	const Quat qb = Quat::fromAxisAngle(axisB, -1.9f);
	const Mat3 ma = Mat3::rotationAxis(axisA, 0.7f);
	const Mat3 mb = Mat3::rotationAxis(axisB, -1.9f);
	const Vec3 v(0.4f, -1.5f, 2.2f);

	EXPECT_TRUE(vecNear((qa * qb) * v, (ma * mb) * v));
	EXPECT_TRUE(vecNear((qa * qb) * v, qa * (qb * v)));
}

TEST(QuatRotateVector, WorksInDouble)
{
	const Quatd q = Quatd::fromAxisAngle(Vec3d::UNIT_Y, std::numbers::pi / 2);
	EXPECT_TRUE((q * Vec3d::UNIT_Z).nearlyEqual(Vec3d::UNIT_X, 1e-12));
}

// =============================================================================================
// Step 3: matrix conversions, toAxisAngle, fromEuler
// =============================================================================================

namespace {
	// Same rotation, checked component by component up to the sign (double cover).
	// Stricter than sameRotation, whose |dot| is very flat near 1.
	::testing::AssertionResult sameRotationNear(const Quat& actual, const Quat& expected, float epsilon = 1e-4f)
	{
		if (actual.nearlyEqual(expected, epsilon) || actual.nearlyEqual(-expected, epsilon))
			return ::testing::AssertionSuccess();
		return ::testing::AssertionFailure() << actual << " is not the same rotation as " << expected;
	}

	::testing::AssertionResult matNear(const Mat3& actual, const Mat3& expected, float epsilon = 1e-5f)
	{
		if (actual.nearlyEqual(expected, epsilon))
			return ::testing::AssertionSuccess();
		return ::testing::AssertionFailure() << actual << " is not near " << expected;
	}

	// Axes and angles covering every case: aligned and oblique axes, small angles,
	// angles near and beyond pi, negative angles.
	const Vec3 testAxes[] = { Vec3::UNIT_X, Vec3::UNIT_Y, Vec3::UNIT_Z, Vec3::NEGATIVE_UNIT_Y,
		Vec3(1, 2, 3).normalisedCopy(), Vec3(-2, 1, 0.5f).normalisedCopy(), Vec3(1, 1, 1).normalisedCopy() };
	const float testAngles[] = { 0.1f, 0.7f, -1.1f, pi / 2, 2.5f, 3.1f, pi, -3.0f, 4.0f };
}

// ---------------------------------------------------------------------------------------------
// toRotationMatrix
// ---------------------------------------------------------------------------------------------

static_assert(std::is_same_v<decltype(Quat().toRotationMatrix()), Mat3>);

TEST(QuatToMatrix, IdentityGivesIdentity)
{
	EXPECT_TRUE(matNear(Quat::IDENTITY.toRotationMatrix(), Mat3::IDENTITY));
}

TEST(QuatToMatrix, MatchesRotationAxis)
{
	for (const Vec3& axis : testAxes)
		for (float angle : testAngles)
			EXPECT_TRUE(matNear(Quat::fromAxisAngle(axis, angle).toRotationMatrix(), Mat3::rotationAxis(axis, angle)))
				<< "axis = " << axis << ", angle = " << angle;
}

TEST(QuatToMatrix, MatrixTimesVectorMatchesQuatTimesVector)
{
	// ADR-0008, Consequences: q.toRotationMatrix() * v == q * v.
	const Vec3 v(0.4f, -1.5f, 2.2f);
	for (const Vec3& axis : testAxes)
		for (float angle : testAngles)
		{
			const Quat q = Quat::fromAxisAngle(axis, angle);
			EXPECT_TRUE(vecNear(q.toRotationMatrix() * v, q * v)) << "axis = " << axis << ", angle = " << angle;
		}
}

TEST(QuatToMatrix, ProductMatchesMatrixProduct)
{
	// ADR-0008, section 7: (q1 * q2).toRotationMatrix() == q1.toRotationMatrix() * q2.toRotationMatrix().
	const Quat a = someRotationA();
	const Quat b = someRotationB();
	EXPECT_TRUE(matNear((a * b).toRotationMatrix(), a.toRotationMatrix() * b.toRotationMatrix()));
	EXPECT_TRUE(matNear((b * a).toRotationMatrix(), b.toRotationMatrix() * a.toRotationMatrix()));
}

TEST(QuatToMatrix, QAndMinusQGiveTheSameMatrix)
{
	const Quat q = someRotationA();
	EXPECT_TRUE(matNear(q.toRotationMatrix(), (-q).toRotationMatrix()));
}

TEST(QuatToMatrix, ResultIsARotationMatrix)
{
	// Orthonormal (its transpose is its inverse) and no mirror (determinant +1).
	const Mat3 m = someRotationB().toRotationMatrix();
	EXPECT_TRUE(matNear(m * m.transposed(), Mat3::IDENTITY));
	EXPECT_NEAR(m.determinant(), 1.0f, 1e-5f);
}

TEST(QuatToMatrix, Mat4GoesThroughMat3)
{
	// ADR-0008, section 7: a Mat4 is obtained through Mat4(Mat3).
	const Quat q = someRotationA();
	const Mat4 m(q.toRotationMatrix());
	const Vec3 v(0.4f, -1.5f, 2.2f);

	EXPECT_TRUE(vecNear(m.transformDirection(v), q * v));
	EXPECT_TRUE(vecNear(m.transformPoint(v), q * v));	// no translation
}

// ---------------------------------------------------------------------------------------------
// fromRotationMatrix
// ---------------------------------------------------------------------------------------------

static_assert(std::is_same_v<decltype(Quat::fromRotationMatrix(Mat3())), Quat>);

TEST(QuatFromMatrix, IdentityGivesIdentity)
{
	EXPECT_TRUE(sameRotationNear(Quat::fromRotationMatrix(Mat3::IDENTITY), Quat::IDENTITY));
}

TEST(QuatFromMatrix, InvertsRotationAxis)
{
	for (const Vec3& axis : testAxes)
		for (float angle : testAngles)
			EXPECT_TRUE(sameRotationNear(Quat::fromRotationMatrix(Mat3::rotationAxis(axis, angle)),
				Quat::fromAxisAngle(axis, angle))) << "axis = " << axis << ", angle = " << angle;
}

TEST(QuatFromMatrix, HalfTurnsAboutEachAxis)
{
	// Trace -1: the cases where w is 0 and the trace-based formula alone would divide by 0.
	// Each one makes a different diagonal element the largest.
	EXPECT_TRUE(sameRotationNear(Quat::fromRotationMatrix(Mat3::rotationX(pi)), Quat(1, 0, 0, 0)));
	EXPECT_TRUE(sameRotationNear(Quat::fromRotationMatrix(Mat3::rotationY(pi)), Quat(0, 1, 0, 0)));
	EXPECT_TRUE(sameRotationNear(Quat::fromRotationMatrix(Mat3::rotationZ(pi)), Quat(0, 0, 1, 0)));
}

TEST(QuatFromMatrix, RoundTripThroughTheMatrix)
{
	for (const Vec3& axis : testAxes)
		for (float angle : testAngles)
		{
			const Quat q = Quat::fromAxisAngle(axis, angle);
			EXPECT_TRUE(sameRotationNear(Quat::fromRotationMatrix(q.toRotationMatrix()), q))
				<< "axis = " << axis << ", angle = " << angle;
		}
}

TEST(QuatFromMatrix, ResultHasUnitLength)
{
	for (float angle : testAngles)
		EXPECT_NEAR(Quat::fromRotationMatrix(Mat3::rotationAxis(Vec3(1, 2, 3).normalisedCopy(), angle)).length(), 1.0f, 1e-5f)
			<< "angle = " << angle;
}

TEST(QuatFromMatrix, WorksInDouble)
{
	const Quatd q = Quatd::fromRotationMatrix(lattice::math::Mat3d::rotationY(std::numbers::pi / 2));
	const Quatd expected = Quatd::fromAxisAngle(Vec3d::UNIT_Y, std::numbers::pi / 2);
	EXPECT_TRUE(q.nearlyEqual(expected, 1e-12) || q.nearlyEqual(-expected, 1e-12));
}

// ---------------------------------------------------------------------------------------------
// toAxisAngle
// ---------------------------------------------------------------------------------------------

TEST(QuatToAxisAngle, GivesBackTheAxisAndTheAngle)
{
	// For angles in (0, pi], the axis and the angle come back as they were given.
	const float angles[] = { 0.3f, 1.0f, pi / 2, 2.5f, pi };
	for (const Vec3& axis : testAxes)
		for (float angle : angles)
		{
			Vec3 outAxis;
			float outAngle = 0;
			Quat::fromAxisAngle(axis, angle).toAxisAngle(outAxis, outAngle);

			EXPECT_TRUE(vecNear(outAxis, axis, 1e-4f)) << "axis = " << axis << ", angle = " << angle;
			EXPECT_NEAR(outAngle, angle, 1e-4f) << "axis = " << axis << ", angle = " << angle;
		}
}

TEST(QuatToAxisAngle, AngleIsBetweenZeroAndTwoPi)
{
	for (const Vec3& axis : testAxes)
		for (float angle : testAngles)
		{
			Vec3 outAxis;
			float outAngle = -1;
			Quat::fromAxisAngle(axis, angle).toAxisAngle(outAxis, outAngle);

			EXPECT_GE(outAngle, 0.0f);
			EXPECT_LE(outAngle, 2 * pi + 1e-5f);
		}
}

TEST(QuatToAxisAngle, AnyRotationRoundTrips)
{
	// Negative angles, angles beyond pi and -q may come back as another axis-angle pair
	// (-axis, or 2 pi - angle), but always the same rotation.
	for (const Vec3& axis : testAxes)
		for (float angle : testAngles)
			for (const Quat& q : { Quat::fromAxisAngle(axis, angle), -Quat::fromAxisAngle(axis, angle) })
			{
				Vec3 outAxis;
				float outAngle = 0;
				q.toAxisAngle(outAxis, outAngle);

				EXPECT_NEAR(outAxis.length(), 1.0f, 1e-4f);
				EXPECT_TRUE(sameRotationNear(Quat::fromAxisAngle(outAxis, outAngle), q))
					<< "axis = " << axis << ", angle = " << angle;
			}
}

TEST(QuatToAxisAngle, IdentityGivesZeroAngleAndAUnitAxis)
{
	// The axis of "no rotation" is arbitrary, but it must still be a valid unit axis.
	Vec3 axis;
	float angle = -1;
	Quat::IDENTITY.toAxisAngle(axis, angle);

	EXPECT_NEAR(angle, 0.0f, 1e-6f);
	EXPECT_NEAR(axis.length(), 1.0f, 1e-6f);
}

TEST(QuatToAxisAngle, SlightlyTooLongQuaternionDoesNotGiveNaN)
{
	// Rounding can push w a hair above 1: acos must not receive it as is.
	Vec3 axis;
	float angle = -1;
	Quat(0, 0, 0, 1.0000001f).toAxisAngle(axis, angle);

	EXPECT_FALSE(std::isnan(angle));
	EXPECT_NEAR(angle, 0.0f, 1e-3f);
	EXPECT_FALSE(std::isnan(axis.x) || std::isnan(axis.y) || std::isnan(axis.z));
}

// ---------------------------------------------------------------------------------------------
// fromEuler(pitch, yaw, roll): roll (Z), then pitch (X), then yaw (Y)
// ---------------------------------------------------------------------------------------------

static_assert(std::is_same_v<decltype(Quat::fromEuler(0.0f, 0.0f, 0.0f)), Quat>);

TEST(QuatFromEuler, ZeroAnglesGiveTheIdentity)
{
	EXPECT_TRUE(sameRotationNear(Quat::fromEuler(0, 0, 0), Quat::IDENTITY));
}

TEST(QuatFromEuler, EachAngleAloneIsARotationAboutItsAxis)
{
	EXPECT_TRUE(sameRotationNear(Quat::fromEuler(0.6f, 0, 0), Quat::fromAxisAngle(Vec3::UNIT_X, 0.6f)));	// pitch
	EXPECT_TRUE(sameRotationNear(Quat::fromEuler(0, 0.6f, 0), Quat::fromAxisAngle(Vec3::UNIT_Y, 0.6f)));	// yaw
	EXPECT_TRUE(sameRotationNear(Quat::fromEuler(0, 0, 0.6f), Quat::fromAxisAngle(Vec3::UNIT_Z, 0.6f)));	// roll
}

TEST(QuatFromEuler, MatchesTheProductYawPitchRoll)
{
	// ADR-0008, section 7: fromEuler(p, y, r) == Y(y) * X(p) * Z(r).
	const float pitches[] = { 0.3f, -0.8f, 1.2f };
	const float yaws[] = { 0.5f, -2.0f, 3.0f };
	const float rolls[] = { 0.2f, -1.4f, 2.6f };

	for (float p : pitches)
		for (float y : yaws)
			for (float r : rolls)
			{
				const Quat expected = Quat::fromAxisAngle(Vec3::UNIT_Y, y)
					* Quat::fromAxisAngle(Vec3::UNIT_X, p)
					* Quat::fromAxisAngle(Vec3::UNIT_Z, r);
				EXPECT_TRUE(sameRotationNear(Quat::fromEuler(p, y, r), expected))
					<< "pitch = " << p << ", yaw = " << y << ", roll = " << r;
			}
}

TEST(QuatFromEuler, PitchIsAppliedBeforeYaw)
{
	// Pitch +90 first sends forward (+Z) to -Y, which the yaw then leaves alone.
	// (Yaw first would give +X, which the pitch would then leave alone.)
	EXPECT_TRUE(vecNear(Quat::fromEuler(pi / 2, pi / 2, 0) * Vec3::UNIT_Z, Vec3::NEGATIVE_UNIT_Y));
}

TEST(QuatFromEuler, RollIsAppliedBeforeYaw)
{
	// Roll +90 first sends right (+X) to +Y, which the yaw then leaves alone.
	// (Yaw first would give -Z, which the roll would then leave alone.)
	EXPECT_TRUE(vecNear(Quat::fromEuler(0, pi / 2, pi / 2) * Vec3::UNIT_X, Vec3::UNIT_Y));
}

TEST(QuatFromEuler, YawTurnsTheHead)
{
	// A Y-up camera looking forward, turned by the yaw only.
	const float yaw = 0.8f;
	EXPECT_TRUE(vecNear(Quat::fromEuler(0, yaw, 0) * Vec3::UNIT_Z, Vec3(std::sin(yaw), 0, std::cos(yaw))));
}

TEST(QuatFromEuler, ResultHasUnitLength)
{
	EXPECT_NEAR(Quat::fromEuler(0.3f, -2.0f, 2.6f).length(), 1.0f, 1e-6f);
}

// =============================================================================================
// Step 4: slerp and nlerp
// =============================================================================================

namespace {
	Quat aboutY(float angle)
	{
		return Quat::fromAxisAngle(Vec3::UNIT_Y, angle);
	}
}

static_assert(std::is_same_v<decltype(Quat::slerp(Quat(), Quat(), 0.5f)), Quat>);
static_assert(std::is_same_v<decltype(Quat::nlerp(Quat(), Quat(), 0.5f)), Quat>);

// ---------------------------------------------------------------------------------------------
// slerp
// ---------------------------------------------------------------------------------------------

TEST(QuatSlerp, EndpointsGiveTheInputs)
{
	const Quat a = someRotationA();
	const Quat b = aboutY(1.0f);	// a.dotProduct(b) > 0: no sign flip
	ASSERT_GT(a.dotProduct(b), 0.0f);

	EXPECT_TRUE(quatNear(Quat::slerp(a, b, 0.0f), a));
	EXPECT_TRUE(quatNear(Quat::slerp(a, b, 1.0f), b));
}

TEST(QuatSlerp, MovesAtConstantAngularSpeed)
{
	// Between two rotations about the same axis, slerp at t is the rotation of t * angle.
	for (float t : { 0.1f, 0.25f, 0.5f, 0.8f })
		EXPECT_TRUE(sameRotationNear(Quat::slerp(Quat::IDENTITY, aboutY(2.0f), t), aboutY(2.0f * t))) << "t = " << t;
}

TEST(QuatSlerp, ResultHasUnitLength)
{
	const Quat a = someRotationA();
	const Quat b = someRotationB();
	for (float t = 0.0f; t <= 1.0f; t += 0.125f)
		EXPECT_NEAR(Quat::slerp(a, b, t).length(), 1.0f, 1e-5f) << "t = " << t;
}

TEST(QuatSlerp, TakesTheShortestPathWhenTheSignIsFlipped)
{
	// -aboutY(1) is the same rotation as aboutY(1): halfway must be aboutY(0.5),
	// not a detour through the other side of the sphere.
	EXPECT_TRUE(sameRotationNear(Quat::slerp(Quat::IDENTITY, -aboutY(1.0f), 0.5f), aboutY(0.5f)));
}

TEST(QuatSlerp, TakesTheShortestPathBeyondHalfATurn)
{
	// 5 radians about Y is also 5 - 2 pi = -1.28 radians: the short way is backwards.
	const float shortAngle = 5.0f - 2 * pi;
	EXPECT_TRUE(sameRotationNear(Quat::slerp(Quat::IDENTITY, aboutY(5.0f), 0.5f), aboutY(shortAngle / 2)));
}

TEST(QuatSlerp, TIsNotClamped)
{
	// Extrapolation: t = 2 goes twice as far, t = -1 goes the other way.
	EXPECT_TRUE(sameRotationNear(Quat::slerp(Quat::IDENTITY, aboutY(0.4f), 2.0f), aboutY(0.8f)));
	EXPECT_TRUE(sameRotationNear(Quat::slerp(Quat::IDENTITY, aboutY(0.4f), -1.0f), aboutY(-0.4f)));
}

TEST(QuatSlerp, NearlyIdenticalInputsDoNotGiveNaN)
{
	// sin(angle) is close to 0 there: the formula must not divide by it.
	const Quat a = someRotationA();
	const Quat b = (a * aboutY(1e-6f)).normalisedCopy();
	const Quat r = Quat::slerp(a, b, 0.5f);

	EXPECT_FALSE(std::isnan(r.x) || std::isnan(r.y) || std::isnan(r.z) || std::isnan(r.w));
	EXPECT_TRUE(sameRotationNear(r, a));
	EXPECT_TRUE(quatNear(Quat::slerp(a, a, 0.3f), a));
}

TEST(QuatSlerp, QAndMinusQStayOnTheSameRotation)
{
	const Quat q = someRotationA();
	EXPECT_TRUE(sameRotationNear(Quat::slerp(q, -q, 0.5f), q));
}

TEST(QuatSlerp, WorksInDouble)
{
	const Quatd r = Quatd::slerp(Quatd::IDENTITY, Quatd::fromAxisAngle(Vec3d::UNIT_Y, 1.0), 0.5);
	const Quatd expected = Quatd::fromAxisAngle(Vec3d::UNIT_Y, 0.5);
	EXPECT_TRUE(r.nearlyEqual(expected, 1e-12));
}

// ---------------------------------------------------------------------------------------------
// nlerp
// ---------------------------------------------------------------------------------------------

TEST(QuatNlerp, EndpointsGiveTheInputs)
{
	const Quat a = someRotationA();
	const Quat b = aboutY(1.0f);
	EXPECT_TRUE(quatNear(Quat::nlerp(a, b, 0.0f), a));
	EXPECT_TRUE(quatNear(Quat::nlerp(a, b, 1.0f), b));
}

TEST(QuatNlerp, HalfwayIsExactlyTheMiddleRotation)
{
	// By symmetry, the normalised midpoint is the same as slerp at 0.5.
	EXPECT_TRUE(sameRotationNear(Quat::nlerp(Quat::IDENTITY, aboutY(2.0f), 0.5f), aboutY(1.0f)));
}

TEST(QuatNlerp, IsNotConstantSpeed)
{
	// Away from 0.5, nlerp lags behind slerp: that is the price of skipping the trigonometry.
	const Quat n = Quat::nlerp(Quat::IDENTITY, aboutY(2.0f), 0.25f);
	const Quat s = Quat::slerp(Quat::IDENTITY, aboutY(2.0f), 0.25f);
	EXPECT_GT(std::abs(n.y - s.y), 1e-3f);
}

TEST(QuatNlerp, ResultHasUnitLength)
{
	const Quat a = someRotationA();
	const Quat b = someRotationB();
	for (float t = 0.0f; t <= 1.0f; t += 0.125f)
		EXPECT_NEAR(Quat::nlerp(a, b, t).length(), 1.0f, 1e-5f) << "t = " << t;
}

TEST(QuatNlerp, TakesTheShortestPath)
{
	EXPECT_TRUE(sameRotationNear(Quat::nlerp(Quat::IDENTITY, -aboutY(1.0f), 0.5f), aboutY(0.5f)));
	EXPECT_TRUE(sameRotationNear(Quat::nlerp(Quat::IDENTITY, aboutY(5.0f), 0.5f), aboutY((5.0f - 2 * pi) / 2)));
}

TEST(QuaternionEuler, TheAnglesMakeTheSameRotation)
{
	using lattice::math::Quat;
	using lattice::math::toRadians;
	for (const float pitch : { -90.0f, -89.0f, -30.0f, 0.0f, 45.0f, 90.0f, 120.0f })
		for (const float yaw : { -170.0f, 0.0f, 20.0f, 180.0f })
			for (const float roll : { -100.0f, 0.0f, 60.0f })
			{
				const Quat q = Quat::fromEuler(toRadians(pitch), toRadians(yaw), toRadians(roll));
				const auto angles = q.toEuler();
				const Quat again = Quat::fromEuler(angles.x, angles.y, angles.z);
				EXPECT_NEAR(std::abs(q.x * again.x + q.y * again.y + q.z * again.z + q.w * again.w), 1.0f, 1e-4f) << pitch << " " << yaw << " " << roll;
			}
	const auto angles = Quat::fromEuler(toRadians(10.0f), toRadians(20.0f), toRadians(30.0f)).toEuler();
	EXPECT_NEAR(angles.x, toRadians(10.0f), 1e-5f);
	EXPECT_NEAR(angles.y, toRadians(20.0f), 1e-5f);
	EXPECT_NEAR(angles.z, toRadians(30.0f), 1e-5f);
}
