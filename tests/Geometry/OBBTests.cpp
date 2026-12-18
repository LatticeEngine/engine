#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <sstream>
#include <type_traits>

#include "Geometry/AABB.h"
#include "Geometry/OBB.h"
#include "GeometryTestHelpers.h"
#include "Math/Matrix.h"
#include "Math/Quaternion.h"

// ADR-0010, step 2: OBB. Oriented box: center, halfExtents along its local axes, and the
// orientation of those axes as a unit quaternion. Closed: the faces are inside.

namespace {
	using lattice::geometry::AABB;
	using lattice::geometry::OBB;
	using lattice::geometry::test::vecNear;
	using lattice::math::Mat4;
	using lattice::math::Quat;
	using lattice::math::Vec3;

	constexpr float pi = std::numbers::pi_v<float>;

	// Long along its local X (half extent 2), turned by +90 degrees about Y:
	// local X becomes world -Z, local Z becomes world +X (ADR-0007, section 7).
	OBB longBoxTurned()
	{
		return OBB(Vec3(1, 2, 3), Vec3(2, 1, 0.5f), Quat::fromAxisAngle(Vec3::UNIT_Y, pi / 2));
	}

	bool containsNear(const std::array<Vec3, 8>& corners, const Vec3& expected)
	{
		return std::any_of(corners.begin(), corners.end(),
			[&](const Vec3& c) { return c.nearlyEqual(expected, 1e-4f); });
	}
}

static_assert(std::is_trivially_copyable_v<OBB>);
static_assert(std::is_same_v<decltype(OBB::center), Vec3>);
static_assert(std::is_same_v<decltype(OBB::halfExtents), Vec3>);
static_assert(std::is_same_v<decltype(OBB::orientation), Quat>);
static_assert(std::is_same_v<decltype(OBB().axes()), std::array<Vec3, 3>>);
static_assert(std::is_same_v<decltype(OBB().corners()), std::array<Vec3, 8>>);
static_assert(std::is_same_v<decltype(OBB().toAABB()), AABB>);

// ---------------------------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------------------------

TEST(GeometryOBB, DefaultIsAPointWithNoRotation)
{
	const OBB b;
	EXPECT_EQ(b.center, Vec3(0, 0, 0));
	EXPECT_EQ(b.halfExtents, Vec3(0, 0, 0));
	EXPECT_EQ(b.orientation, Quat::IDENTITY);
}

TEST(GeometryOBB, ConstructorKeepsTheMembers)
{
	const Quat q = Quat::fromAxisAngle(Vec3::UNIT_Y, 0.5f);
	const OBB b(Vec3(1, 2, 3), Vec3(4, 5, 6), q);
	EXPECT_EQ(b.center, Vec3(1, 2, 3));
	EXPECT_EQ(b.halfExtents, Vec3(4, 5, 6));
	EXPECT_EQ(b.orientation, q);
}

// ---------------------------------------------------------------------------------------------
// Axes and corners
// ---------------------------------------------------------------------------------------------

TEST(GeometryOBB, AxesWithoutRotationAreTheWorldAxes)
{
	const std::array<Vec3, 3> a = OBB(Vec3(1, 2, 3), Vec3(1, 1, 1), Quat::IDENTITY).axes();
	EXPECT_TRUE(vecNear(a[0], Vec3(1, 0, 0)));
	EXPECT_TRUE(vecNear(a[1], Vec3(0, 1, 0)));
	EXPECT_TRUE(vecNear(a[2], Vec3(0, 0, 1)));
}

TEST(GeometryOBB, AxesFollowTheOrientation)
{
	const std::array<Vec3, 3> a = longBoxTurned().axes();
	EXPECT_TRUE(vecNear(a[0], Vec3(0, 0, -1)));
	EXPECT_TRUE(vecNear(a[1], Vec3(0, 1, 0)));
	EXPECT_TRUE(vecNear(a[2], Vec3(1, 0, 0)));
}

TEST(GeometryOBB, AxesAreOrthonormal)
{
	const OBB b(Vec3(), Vec3(1, 1, 1), Quat::fromAxisAngle(Vec3(1, 2, 3).normalisedCopy(), 0.8f));
	const std::array<Vec3, 3> a = b.axes();
	for (int i = 0; i < 3; ++i)
	{
		EXPECT_NEAR(a[i].length(), 1.0f, 1e-5f);
		for (int j = i + 1; j < 3; ++j)
			EXPECT_NEAR(a[i].dotProduct(a[j]), 0.0f, 1e-5f);
	}
}

TEST(GeometryOBB, CornersWithoutRotationAreTheAABBCorners)
{
	const OBB b(Vec3(2, 4, 6), Vec3(1, 2, 3), Quat::IDENTITY);
	const std::array<Vec3, 8> c = b.corners();
	for (const Vec3& expected : AABB(Vec3(1, 2, 3), Vec3(3, 6, 9)).corners())
		EXPECT_TRUE(containsNear(c, expected)) << expected << " is missing";
}

TEST(GeometryOBB, CornersOfATurnedBox)
{
	// Local X (half 2) along world -Z, local Y (half 1) along Y, local Z (half 0.5) along X.
	const std::array<Vec3, 8> c = longBoxTurned().corners();
	for (float x : { 1.0f - 0.5f, 1.0f + 0.5f })
		for (float y : { 2.0f - 1.0f, 2.0f + 1.0f })
			for (float z : { 3.0f - 2.0f, 3.0f + 2.0f })
				EXPECT_TRUE(containsNear(c, Vec3(x, y, z))) << Vec3(x, y, z) << " is missing";
}

// ---------------------------------------------------------------------------------------------
// contains
// ---------------------------------------------------------------------------------------------

TEST(GeometryOBB, ContainsFollowsTheOrientation)
{
	const OBB b = longBoxTurned();
	EXPECT_TRUE(b.contains(Vec3(1, 2, 3)));		// center
	EXPECT_TRUE(b.contains(Vec3(1, 2, 4.9f)));	// along world Z, the long side now
	EXPECT_TRUE(b.contains(Vec3(1, 2, 1.1f)));
	EXPECT_FALSE(b.contains(Vec3(2.9f, 2, 3)));	// along world X, now the short side (0.5)
	EXPECT_FALSE(b.contains(Vec3(1, 2, 5.1f)));
	EXPECT_FALSE(b.contains(Vec3(1, 3.1f, 3)));
}

TEST(GeometryOBB, FacesAndCornersAreInside)
{
	const OBB b(Vec3(1, 2, 3), Vec3(2, 1, 0.5f), Quat::fromAxisAngle(Vec3(1, 2, 3).normalisedCopy(), 0.8f));
	const std::array<Vec3, 3> a = b.axes();

	// Exactly on a face, then on a corner, pulled in by a hair for rounding.
	EXPECT_TRUE(b.contains(b.center + a[0] * (2.0f - 1e-4f)));
	for (const Vec3& corner : b.corners())
		EXPECT_TRUE(b.contains(b.center + (corner - b.center) * (1.0f - 1e-4f)));
}

TEST(GeometryOBB, PointsJustOutsideEachFaceAreNotContained)
{
	const OBB b(Vec3(1, 2, 3), Vec3(2, 1, 0.5f), Quat::fromAxisAngle(Vec3(1, 2, 3).normalisedCopy(), 0.8f));
	const std::array<Vec3, 3> a = b.axes();
	for (std::size_t i = 0; i < 3; ++i)
	{
		EXPECT_FALSE(b.contains(b.center + a[i] * (b.halfExtents[i] + 0.01f))) << "axis " << i;
		EXPECT_FALSE(b.contains(b.center - a[i] * (b.halfExtents[i] + 0.01f))) << "axis " << i;
	}
}

// ---------------------------------------------------------------------------------------------
// toAABB and fromAABB
// ---------------------------------------------------------------------------------------------

TEST(GeometryOBB, ToAABBWithoutRotationIsTheSameBox)
{
	const AABB a = OBB(Vec3(2, 4, 6), Vec3(1, 2, 3), Quat::IDENTITY).toAABB();
	EXPECT_TRUE(vecNear(a.min, Vec3(1, 2, 3)));
	EXPECT_TRUE(vecNear(a.max, Vec3(3, 6, 9)));
}

TEST(GeometryOBB, ToAABBOfATurnedBox)
{
	// The unit cube turned by 45 degrees about Y reaches sqrt(2) on X and Z.
	const AABB a = OBB(Vec3(0, 0, 0), Vec3(1, 1, 1), Quat::fromAxisAngle(Vec3::UNIT_Y, pi / 4)).toAABB();
	const float r = std::sqrt(2.0f);
	EXPECT_TRUE(vecNear(a.min, Vec3(-r, -1, -r)));
	EXPECT_TRUE(vecNear(a.max, Vec3(r, 1, r)));
}

TEST(GeometryOBB, ToAABBIsTheBoxOfTheCorners)
{
	const OBB b(Vec3(1, 2, 3), Vec3(2, 1, 0.5f), Quat::fromAxisAngle(Vec3(1, 2, 3).normalisedCopy(), 0.8f));
	AABB expected;
	for (const Vec3& corner : b.corners())
		expected.merge(corner);

	const AABB a = b.toAABB();
	EXPECT_TRUE(vecNear(a.min, expected.min, 1e-4f));
	EXPECT_TRUE(vecNear(a.max, expected.max, 1e-4f));
}

TEST(GeometryOBB, FromAABBWithIdentityIsTheSameBox)
{
	const OBB b = OBB::fromAABB(AABB(Vec3(1, 2, 3), Vec3(3, 6, 9)), Mat4::IDENTITY);
	EXPECT_TRUE(vecNear(b.center, Vec3(2, 4, 6)));
	EXPECT_TRUE(vecNear(b.halfExtents, Vec3(1, 2, 3)));
	EXPECT_TRUE(b.orientation.sameRotation(Quat::IDENTITY));
}

TEST(GeometryOBB, FromAABBWithAFullTransform)
{
	// Scale, then rotation, then translation: the scale goes into halfExtents, the rotation into
	// orientation, and the box's center follows the whole matrix.
	const AABB box(Vec3(1, 2, 3), Vec3(3, 6, 9));
	const Vec3 axis = Vec3(1, 2, 3).normalisedCopy();
	const Mat4 m = Mat4::translation(Vec3(5, -2, 1)) * Mat4::rotationAxis(axis, 0.9f) * Mat4::scaling(Vec3(1, 2, 0.5f));
	const OBB b = OBB::fromAABB(box, m);

	EXPECT_TRUE(vecNear(b.center, m.transformPoint(box.center()), 1e-4f));
	EXPECT_TRUE(vecNear(b.halfExtents, Vec3(1, 4, 1.5f), 1e-4f));
	EXPECT_TRUE(b.orientation.sameRotation(Quat::fromAxisAngle(axis, 0.9f), 1e-5f));
}

TEST(GeometryOBB, FromAABBCornersAreTheTransformedCorners)
{
	const AABB box(Vec3(1, 2, 3), Vec3(3, 6, 9));
	const Mat4 m = Mat4::translation(Vec3(5, -2, 1)) * Mat4::rotationAxis(Vec3(1, 2, 3).normalisedCopy(), 0.9f)
		* Mat4::scaling(Vec3(1, 2, 0.5f));
	const std::array<Vec3, 8> c = OBB::fromAABB(box, m).corners();

	for (const Vec3& corner : box.corners())
		EXPECT_TRUE(containsNear(c, m.transformPoint(corner))) << m.transformPoint(corner) << " is missing";
}

TEST(GeometryOBB, Prints)
{
	std::ostringstream out;
	out << OBB(Vec3(1, 2, 3), Vec3(4, 5, 6), Quat::IDENTITY);
	EXPECT_EQ(out.str(), "OBB(center: Vec3(1, 2, 3), halfExtents: Vec3(4, 5, 6), orientation: Quat(0, 0, 0, 1))");
}
