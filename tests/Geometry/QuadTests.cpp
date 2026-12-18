#include <gtest/gtest.h>

#include <array>
#include <sstream>
#include <type_traits>

#include "Geometry/Plane.h"
#include "Geometry/Quad.h"
#include "Geometry/Triangle.h"
#include "GeometryTestHelpers.h"

// ADR-0010, step 2: Quad. A rectangle in 3D: center +- halfU +- halfV, with halfU and halfV
// orthogonal. Its corners are clockwise seen from the front, like Triangle, so the normal is
// halfU x halfV, normalised.

namespace {
	using lattice::geometry::Plane;
	using lattice::geometry::Quad;
	using lattice::geometry::Triangle;
	using lattice::geometry::test::vecNear;
	using lattice::math::Vec3;

	// 4 wide (X), 2 high (Y), centred on (1, 2, 3), facing +Z.
	constexpr Quad facingPlusZ()
	{
		return Quad(Vec3(1, 2, 3), Vec3(2, 0, 0), Vec3(0, 1, 0));
	}

	// A tilted one: halfU and halfV are orthogonal but not aligned with any axis.
	Quad tilted()
	{
		return Quad(Vec3(-1, 0.5f, 2), Vec3(1, 1, 0), Vec3(-0.5f, 0.5f, 2));
	}
}

static_assert(std::is_trivially_copyable_v<Quad>);
static_assert(std::is_same_v<decltype(Quad::center), Vec3>);
static_assert(std::is_same_v<decltype(Quad::halfU), Vec3>);
static_assert(std::is_same_v<decltype(Quad::halfV), Vec3>);
static_assert(std::is_same_v<decltype(Quad().corners()), std::array<Vec3, 4>>);

// No square root: constexpr.
static_assert(facingPlusZ().corners()[0] == Vec3(-1, 1, 3));

TEST(GeometryQuad, DefaultIsAPointAtTheOrigin)
{
	const Quad q;
	EXPECT_EQ(q.center, Vec3(0, 0, 0));
	EXPECT_EQ(q.halfU, Vec3(0, 0, 0));
	EXPECT_EQ(q.halfV, Vec3(0, 0, 0));
}

TEST(GeometryQuad, ConstructorKeepsTheMembers)
{
	const Quad q = facingPlusZ();
	EXPECT_EQ(q.center, Vec3(1, 2, 3));
	EXPECT_EQ(q.halfU, Vec3(2, 0, 0));
	EXPECT_EQ(q.halfV, Vec3(0, 1, 0));
}

// ---------------------------------------------------------------------------------------------
// Corners and winding
// ---------------------------------------------------------------------------------------------

TEST(GeometryQuad, CornersInOrder)
{
	// center - U - V, center + U - V, center + U + V, center - U + V.
	const std::array<Vec3, 4> c = facingPlusZ().corners();
	EXPECT_EQ(c[0], Vec3(-1, 1, 3));
	EXPECT_EQ(c[1], Vec3(3, 1, 3));
	EXPECT_EQ(c[2], Vec3(3, 3, 3));
	EXPECT_EQ(c[3], Vec3(-1, 3, 3));
}

TEST(GeometryQuad, NormalIsHalfUCrossHalfV)
{
	EXPECT_TRUE(vecNear(facingPlusZ().normal(), Vec3(0, 0, 1)));
	EXPECT_TRUE(vecNear(tilted().normal(), tilted().halfU.crossProduct(tilted().halfV).normalisedCopy()));
	EXPECT_NEAR(tilted().normal().length(), 1.0f, 1e-6f);
}

TEST(GeometryQuad, CornersFollowTheTriangleWinding)
{
	// Both triangles of the quad, taken in corner order, face the same way as the quad.
	for (const Quad& q : { facingPlusZ(), tilted() })
	{
		const std::array<Vec3, 4> c = q.corners();
		EXPECT_TRUE(vecNear(Triangle(c[0], c[1], c[2]).normal(), q.normal()));
		EXPECT_TRUE(vecNear(Triangle(c[0], c[2], c[3]).normal(), q.normal()));
	}
}

// ---------------------------------------------------------------------------------------------
// Area and plane
// ---------------------------------------------------------------------------------------------

TEST(GeometryQuad, AreaIsFourTimesTheHalfLengths)
{
	EXPECT_NEAR(facingPlusZ().area(), 8.0f, 1e-5f);	// 4 x 2
	// |halfU| = sqrt(2), |halfV| = sqrt(4.5): area = 4 * sqrt(9) = 12.
	EXPECT_NEAR(tilted().area(), 12.0f, 1e-4f);
}

TEST(GeometryQuad, PlaneHasTheSameNormalAndContainsTheCorners)
{
	for (const Quad& q : { facingPlusZ(), tilted() })
	{
		const Plane p = q.plane();
		EXPECT_TRUE(vecNear(p.normal, q.normal()));
		for (const Vec3& corner : q.corners())
			EXPECT_NEAR(p.signedDistance(corner), 0.0f, 1e-5f);
	}
}

TEST(GeometryQuad, Prints)
{
	std::ostringstream out;
	out << facingPlusZ();
	EXPECT_EQ(out.str(), "Quad(center: Vec3(1, 2, 3), halfU: Vec3(2, 0, 0), halfV: Vec3(0, 1, 0))");
}
