#include <gtest/gtest.h>

#include <sstream>
#include <type_traits>

#include "Geometry/AABB.h"
#include "Geometry/Capsule.h"
#include "Geometry/Segment.h"
#include "GeometryTestHelpers.h"

// ADR-0010, step 2: Capsule. A segment swollen by a radius: a cylinder with two half-spheres
// at its ends. Closed: the surface is inside.

namespace {
	using lattice::geometry::AABB;
	using lattice::geometry::Capsule;
	using lattice::geometry::Segment;
	using lattice::geometry::test::vecNear;
	using lattice::math::Vec3;

	// Standing up: from y = 0 to y = 4, radius 1.
	constexpr Capsule standing()
	{
		return Capsule(Vec3(0, 0, 0), Vec3(0, 4, 0), 1.0f);
	}
}

static_assert(std::is_trivially_copyable_v<Capsule>);
static_assert(std::is_same_v<decltype(Capsule::start), Vec3>);
static_assert(std::is_same_v<decltype(Capsule::end), Vec3>);
static_assert(std::is_same_v<decltype(Capsule::radius), float>);

// No square root: constexpr.
static_assert(standing().segment().end == Vec3(0, 4, 0));
static_assert(standing().toAABB().max == Vec3(1, 5, 1));
static_assert(standing().contains(Vec3(0, 2, 0)));

TEST(GeometryCapsule, DefaultIsAPointAtTheOrigin)
{
	const Capsule c;
	EXPECT_EQ(c.start, Vec3(0, 0, 0));
	EXPECT_EQ(c.end, Vec3(0, 0, 0));
	EXPECT_EQ(c.radius, 0.0f);
}

TEST(GeometryCapsule, ConstructorKeepsTheMembers)
{
	const Capsule c(Vec3(1, 2, 3), Vec3(4, 5, 6), 0.5f);
	EXPECT_EQ(c.start, Vec3(1, 2, 3));
	EXPECT_EQ(c.end, Vec3(4, 5, 6));
	EXPECT_EQ(c.radius, 0.5f);
}

TEST(GeometryCapsule, SegmentIsTheAxis)
{
	const Segment s = standing().segment();
	EXPECT_EQ(s.start, Vec3(0, 0, 0));
	EXPECT_EQ(s.end, Vec3(0, 4, 0));
}

// ---------------------------------------------------------------------------------------------
// contains
// ---------------------------------------------------------------------------------------------

TEST(GeometryCapsule, ContainsPointsOnTheAxis)
{
	EXPECT_TRUE(standing().contains(Vec3(0, 0, 0)));
	EXPECT_TRUE(standing().contains(Vec3(0, 2, 0)));
	EXPECT_TRUE(standing().contains(Vec3(0, 4, 0)));
}

TEST(GeometryCapsule, CylinderPart)
{
	EXPECT_TRUE(standing().contains(Vec3(1, 2, 0)));		// on the surface
	EXPECT_TRUE(standing().contains(Vec3(0.6f, 3, 0.6f)));	// distance 0.85
	EXPECT_FALSE(standing().contains(Vec3(1.01f, 2, 0)));
	EXPECT_FALSE(standing().contains(Vec3(0.75f, 1, 0.75f)));	// distance 1.06
}

TEST(GeometryCapsule, HalfSphereCaps)
{
	// Beyond the ends, the distance is measured to the end point, not to the infinite line.
	EXPECT_TRUE(standing().contains(Vec3(0, 5, 0)));		// top of the cap
	EXPECT_TRUE(standing().contains(Vec3(0, -1, 0)));	// bottom of the cap
	EXPECT_FALSE(standing().contains(Vec3(0, 5.01f, 0)));
	EXPECT_FALSE(standing().contains(Vec3(0, -1.01f, 0)));

	// Diagonally above the top end: within the cylinder's radius from the axis line,
	// but too far from the end point.
	EXPECT_TRUE(standing().contains(Vec3(0.7f, 4.7f, 0)));	// distance 0.99
	EXPECT_FALSE(standing().contains(Vec3(0.72f, 4.72f, 0)));	// distance 1.018
}

TEST(GeometryCapsule, ObliqueCapsule)
{
	const Capsule c(Vec3(1, 1, 1), Vec3(3, 3, 3), 0.5f);
	EXPECT_TRUE(c.contains(Vec3(2, 2, 2)));
	EXPECT_TRUE(c.contains(Vec3(2, 2, 2) + Vec3(1, -1, 0).normalisedCopy() * 0.49f));
	EXPECT_FALSE(c.contains(Vec3(2, 2, 2) + Vec3(1, -1, 0).normalisedCopy() * 0.51f));
}

TEST(GeometryCapsule, DegenerateCapsuleIsASphere)
{
	// start == end is allowed: the segment is a point, and the capsule a sphere.
	const Capsule c(Vec3(1, 2, 3), Vec3(1, 2, 3), 2.0f);
	EXPECT_TRUE(c.contains(Vec3(1, 2, 5)));
	EXPECT_TRUE(c.contains(Vec3(2, 3, 4)));
	EXPECT_FALSE(c.contains(Vec3(1, 2, 5.01f)));
}

// ---------------------------------------------------------------------------------------------
// toAABB
// ---------------------------------------------------------------------------------------------

TEST(GeometryCapsule, ToAABBOfAStandingCapsule)
{
	const AABB b = standing().toAABB();
	EXPECT_EQ(b.min, Vec3(-1, -1, -1));
	EXPECT_EQ(b.max, Vec3(1, 5, 1));
}

TEST(GeometryCapsule, ToAABBOfAnObliqueCapsule)
{
	// The box of the two end spheres; the order of start and end does not matter.
	const AABB b = Capsule(Vec3(3, -1, 2), Vec3(1, 4, 2), 0.5f).toAABB();
	EXPECT_TRUE(vecNear(b.min, Vec3(0.5f, -1.5f, 1.5f)));
	EXPECT_TRUE(vecNear(b.max, Vec3(3.5f, 4.5f, 2.5f)));
}

TEST(GeometryCapsule, Prints)
{
	std::ostringstream out;
	out << standing();
	EXPECT_EQ(out.str(), "Capsule(start: Vec3(0, 0, 0), end: Vec3(0, 4, 0), radius: 1)");
}
