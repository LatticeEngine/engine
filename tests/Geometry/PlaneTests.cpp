#include <gtest/gtest.h>

#include <sstream>
#include <type_traits>

#include "Geometry/Plane.h"
#include "GeometryTestHelpers.h"

// ADR-0010, step 1: Plane. Points p with normal . p + d == 0, normal unit length.
// signedDistance(p) = normal . p + d, positive on the side the normal points to.

namespace {
	using lattice::geometry::Plane;
	using lattice::geometry::test::vecNear;
	using lattice::math::Vec3;

	// The plane y = 2, normal up.
	Plane groundAtTwo()
	{
		return Plane(Vec3(0, 1, 0), -2.0f);
	}
}

static_assert(std::is_trivially_copyable_v<Plane>);
static_assert(std::is_same_v<decltype(Plane::normal), Vec3>);
static_assert(std::is_same_v<decltype(Plane::d), float>);

// No square root needed: constexpr.
static_assert(Plane(Vec3(0, 1, 0), -2.0f).signedDistance(Vec3(5, 7, 5)) == 5.0f);
static_assert(Plane(Vec3(0, 1, 0), -2.0f).project(Vec3(5, 7, 5)) == Vec3(5, 2, 5));
static_assert(Plane(Vec3(0, 1, 0), -2.0f).flipped().d == 2.0f);

// ---------------------------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------------------------

TEST(GeometryPlane, DefaultIsTheGround)
{
	const Plane p;
	EXPECT_EQ(p.normal, Vec3(0, 1, 0));
	EXPECT_EQ(p.d, 0.0f);
}

TEST(GeometryPlane, ConstructorKeepsNormalAndD)
{
	const Plane p(Vec3(1, 0, 0), 3.0f);
	EXPECT_EQ(p.normal, Vec3(1, 0, 0));
	EXPECT_EQ(p.d, 3.0f);
}

TEST(GeometryPlane, FromPointNormal)
{
	const Plane p = Plane::fromPointNormal(Vec3(4, 2, -1), Vec3(0, 1, 0));
	EXPECT_EQ(p.normal, Vec3(0, 1, 0));
	EXPECT_EQ(p.d, -2.0f);
	EXPECT_NEAR(p.signedDistance(Vec3(4, 2, -1)), 0.0f, 1e-6f);
}

TEST(GeometryPlane, FromPointNormalWithAnObliqueNormal)
{
	const Vec3 n = Vec3(1, 2, 3).normalisedCopy();
	const Vec3 point(5, -1, 2);
	const Plane p = Plane::fromPointNormal(point, n);

	EXPECT_NEAR(p.signedDistance(point), 0.0f, 1e-5f);
	EXPECT_NEAR(p.signedDistance(point + n * 2.5f), 2.5f, 1e-5f);
}

TEST(GeometryPlane, FromPointsFollowsTheTriangleWinding)
{
	// ADR-0010, section 3: seen from -Z, a, b, c are clockwise (a, up, right),
	// so the normal points toward the viewer, to -Z.
	const Plane p = Plane::fromPoints(Vec3(0, 0, 0), Vec3(0, 1, 0), Vec3(1, 0, 0));
	EXPECT_TRUE(vecNear(p.normal, Vec3(0, 0, -1)));
	EXPECT_NEAR(p.d, 0.0f, 1e-6f);
}

TEST(GeometryPlane, FromPointsOtherOrderFlipsTheNormal)
{
	const Plane p = Plane::fromPoints(Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0));
	EXPECT_TRUE(vecNear(p.normal, Vec3(0, 0, 1)));
}

TEST(GeometryPlane, FromPointsOffTheOrigin)
{
	// Three points on y = 2.
	const Plane p = Plane::fromPoints(Vec3(0, 2, 0), Vec3(0, 2, 1), Vec3(1, 2, 0));
	EXPECT_TRUE(vecNear(p.normal, Vec3(0, 1, 0)));
	EXPECT_NEAR(p.d, -2.0f, 1e-5f);
}

TEST(GeometryPlane, FromPointsNormalHasUnitLength)
{
	const Plane p = Plane::fromPoints(Vec3(1, 0, 0), Vec3(0, 3, 0), Vec3(0, 0, 7));
	EXPECT_NEAR(p.normal.length(), 1.0f, 1e-6f);
	EXPECT_NEAR(p.signedDistance(Vec3(1, 0, 0)), 0.0f, 1e-5f);
	EXPECT_NEAR(p.signedDistance(Vec3(0, 3, 0)), 0.0f, 1e-5f);
	EXPECT_NEAR(p.signedDistance(Vec3(0, 0, 7)), 0.0f, 1e-5f);
}

// ---------------------------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------------------------

TEST(GeometryPlane, SignedDistanceIsPositiveInFront)
{
	const Plane p = groundAtTwo();
	EXPECT_EQ(p.signedDistance(Vec3(5, 7, 5)), 5.0f);
	EXPECT_EQ(p.signedDistance(Vec3(-3, -1, 8)), -3.0f);
	EXPECT_EQ(p.signedDistance(Vec3(9, 2, 9)), 0.0f);
}

TEST(GeometryPlane, ProjectGivesTheClosestPointOnThePlane)
{
	const Plane p = groundAtTwo();
	EXPECT_EQ(p.project(Vec3(5, 7, 5)), Vec3(5, 2, 5));
	EXPECT_EQ(p.project(Vec3(-3, -1, 8)), Vec3(-3, 2, 8));
	EXPECT_EQ(p.project(Vec3(9, 2, 9)), Vec3(9, 2, 9));
}

TEST(GeometryPlane, ProjectWithAnObliqueNormal)
{
	const Plane p = Plane::fromPointNormal(Vec3(1, 1, 1), Vec3(1, 1, 1).normalisedCopy());
	const Vec3 projected = p.project(Vec3(5, -2, 4));
	EXPECT_NEAR(p.signedDistance(projected), 0.0f, 1e-5f);
	// The move is along the normal only.
	const Vec3 move = Vec3(5, -2, 4) - projected;
	EXPECT_NEAR(move.crossProduct(p.normal).length(), 0.0f, 1e-5f);
}

TEST(GeometryPlane, FlippedSwapsFrontAndBack)
{
	const Plane p = groundAtTwo();
	const Plane f = p.flipped();

	EXPECT_EQ(f.normal, Vec3(0, -1, 0));
	EXPECT_EQ(f.d, 2.0f);
	EXPECT_EQ(f.signedDistance(Vec3(5, 7, 5)), -5.0f);
	EXPECT_EQ(p.normal, Vec3(0, 1, 0));	// the original is left alone
}

TEST(GeometryPlane, Prints)
{
	std::ostringstream out;
	out << groundAtTwo();
	EXPECT_EQ(out.str(), "Plane(normal: Vec3(0, 1, 0), d: -2)");
}
