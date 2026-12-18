#include <gtest/gtest.h>

#include <sstream>
#include <type_traits>

#include "Geometry/Plane.h"
#include "Geometry/Triangle.h"
#include "GeometryTestHelpers.h"

// ADR-0010, step 2: Triangle. normal() = (b - a) x (c - a), normalised: it points toward a viewer
// who sees a, b, c clockwise (Direct3D's default front face, in our left-handed system).

namespace {
	using lattice::geometry::Plane;
	using lattice::geometry::Triangle;
	using lattice::geometry::test::vecNear;
	using lattice::math::Vec3;

	// Seen from -Z (looking toward +Z, X right, Y up): the origin, up, then right. Clockwise.
	constexpr Triangle clockwiseFromMinusZ()
	{
		return Triangle(Vec3(0, 0, 0), Vec3(0, 1, 0), Vec3(1, 0, 0));
	}
}

static_assert(std::is_trivially_copyable_v<Triangle>);
static_assert(std::is_same_v<decltype(Triangle::a), Vec3>);
static_assert(std::is_same_v<decltype(Triangle::b), Vec3>);
static_assert(std::is_same_v<decltype(Triangle::c), Vec3>);

// No square root: constexpr.
static_assert(clockwiseFromMinusZ().unnormalisedNormal() == Vec3(0, 0, -1));
static_assert(Triangle(Vec3(0, 0, 0), Vec3(3, 0, 0), Vec3(0, 6, 0)).centroid() == Vec3(1, 2, 0));

TEST(GeometryTriangle, DefaultIsDegenerateAtTheOrigin)
{
	const Triangle t;
	EXPECT_EQ(t.a, Vec3(0, 0, 0));
	EXPECT_EQ(t.b, Vec3(0, 0, 0));
	EXPECT_EQ(t.c, Vec3(0, 0, 0));
}

TEST(GeometryTriangle, ConstructorKeepsTheVertices)
{
	const Triangle t(Vec3(1, 2, 3), Vec3(4, 5, 6), Vec3(7, 8, 10));
	EXPECT_EQ(t.a, Vec3(1, 2, 3));
	EXPECT_EQ(t.b, Vec3(4, 5, 6));
	EXPECT_EQ(t.c, Vec3(7, 8, 10));
}

// ---------------------------------------------------------------------------------------------
// Normal and winding
// ---------------------------------------------------------------------------------------------

TEST(GeometryTriangle, ClockwiseSeenFromMinusZHasANormalTowardMinusZ)
{
	// ADR-0010, Consequences: a triangle seen clockwise from -Z has a normal pointing to -Z.
	EXPECT_TRUE(vecNear(clockwiseFromMinusZ().normal(), Vec3(0, 0, -1)));
}

TEST(GeometryTriangle, ReversedWindingFlipsTheNormal)
{
	const Triangle t(Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0));
	EXPECT_TRUE(vecNear(t.normal(), Vec3(0, 0, 1)));
}

TEST(GeometryTriangle, RotatingTheVerticesKeepsTheNormal)
{
	// a, b, c and b, c, a are the same triangle with the same winding.
	const Triangle t(Vec3(1, 0, 2), Vec3(3, 1, -1), Vec3(0, 4, 1));
	EXPECT_TRUE(vecNear(Triangle(t.b, t.c, t.a).normal(), t.normal()));
	EXPECT_TRUE(vecNear(Triangle(t.c, t.a, t.b).normal(), t.normal()));
}

TEST(GeometryTriangle, NormalHasUnitLength)
{
	const Triangle t(Vec3(1, 0, 2), Vec3(30, 10, -10), Vec3(0, 40, 10));
	EXPECT_NEAR(t.normal().length(), 1.0f, 1e-6f);
}

TEST(GeometryTriangle, UnnormalisedNormalLengthIsTwiceTheArea)
{
	const Triangle t(Vec3(0, 0, 0), Vec3(3, 0, 0), Vec3(0, 4, 0));
	EXPECT_EQ(t.unnormalisedNormal(), Vec3(0, 0, 12));
	EXPECT_NEAR(t.unnormalisedNormal().length(), 2.0f * t.area(), 1e-5f);
}

// ---------------------------------------------------------------------------------------------
// Area, centroid, plane
// ---------------------------------------------------------------------------------------------

TEST(GeometryTriangle, Area)
{
	// Right triangle with legs 3 and 4.
	EXPECT_NEAR(Triangle(Vec3(0, 0, 0), Vec3(3, 0, 0), Vec3(0, 4, 0)).area(), 6.0f, 1e-6f);
	// Same triangle moved and turned: same area.
	EXPECT_NEAR(Triangle(Vec3(1, 1, 1), Vec3(1, 1, 4), Vec3(1, 5, 1)).area(), 6.0f, 1e-6f);
}

TEST(GeometryTriangle, DegenerateTriangleHasZeroArea)
{
	// Aligned points: allowed, but there is no normal.
	EXPECT_EQ(Triangle(Vec3(0, 0, 0), Vec3(1, 1, 1), Vec3(2, 2, 2)).area(), 0.0f);
	EXPECT_EQ(Triangle().area(), 0.0f);
}

TEST(GeometryTriangle, CentroidIsTheAverageOfTheVertices)
{
	EXPECT_TRUE(vecNear(Triangle(Vec3(1, 2, 3), Vec3(4, -2, 0), Vec3(-2, 3, 6)).centroid(), Vec3(1, 1, 3)));
}

TEST(GeometryTriangle, PlaneHasTheSameNormalAndContainsTheVertices)
{
	const Triangle t(Vec3(1, 0, 2), Vec3(3, 1, -1), Vec3(0, 4, 1));
	const Plane p = t.plane();

	EXPECT_TRUE(vecNear(p.normal, t.normal()));
	EXPECT_NEAR(p.signedDistance(t.a), 0.0f, 1e-5f);
	EXPECT_NEAR(p.signedDistance(t.b), 0.0f, 1e-5f);
	EXPECT_NEAR(p.signedDistance(t.c), 0.0f, 1e-5f);
}

TEST(GeometryTriangle, PlaneMatchesPlaneFromPoints)
{
	// ADR-0010, Consequences: Plane::fromPoints(a, b, c).normal == Triangle(a, b, c).normal().
	const Vec3 a(1, 0, 2), b(3, 1, -1), c(0, 4, 1);
	const Plane fromPoints = Plane::fromPoints(a, b, c);
	EXPECT_TRUE(vecNear(Triangle(a, b, c).normal(), fromPoints.normal));
	EXPECT_NEAR(Triangle(a, b, c).plane().d, fromPoints.d, 1e-5f);
}

TEST(GeometryTriangle, Prints)
{
	std::ostringstream out;
	out << Triangle(Vec3(1, 2, 3), Vec3(4, 5, 6), Vec3(7, 8, 9));
	EXPECT_EQ(out.str(), "Triangle(a: Vec3(1, 2, 3), b: Vec3(4, 5, 6), c: Vec3(7, 8, 9))");
}
