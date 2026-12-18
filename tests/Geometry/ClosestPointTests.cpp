#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <type_traits>
#include <vector>

#include "Geometry/AABB.h"
#include "Geometry/Capsule.h"
#include "Geometry/Intersection.h"
#include "Geometry/OBB.h"
#include "Geometry/Plane.h"
#include "Geometry/Segment.h"
#include "Geometry/Sphere.h"
#include "Geometry/Triangle.h"
#include "GeometryTestHelpers.h"
#include "Math/Quaternion.h"

// ADR-0010, step 3: closest points and distances, free functions in Geometry/Intersection.h.
//
//   Vec3  closestPoint(shape, point)      for Segment, Plane, Triangle, Sphere, AABB, OBB, Capsule
//   float squaredDistance(shape, point)   same shapes
//   closestPoints(Segment, Segment)       both points, as .first and .second
//
// Segments, planes and triangles are curves and surfaces: the closest point is on them.
// Spheres, boxes and capsules are closed solids (ADR-0010, section 3): a point inside is its own
// closest point, at distance 0.

namespace {
	using lattice::geometry::AABB;
	using lattice::geometry::Capsule;
	using lattice::geometry::OBB;
	using lattice::geometry::Plane;
	using lattice::geometry::Segment;
	using lattice::geometry::Sphere;
	using lattice::geometry::Triangle;
	using lattice::geometry::closestPoint;
	using lattice::geometry::closestPoints;
	using lattice::geometry::squaredDistance;
	using lattice::geometry::test::vecNear;
	using lattice::math::Quat;
	using lattice::math::Vec3;

	constexpr float pi = std::numbers::pi_v<float>;

	// Deterministic "random" points, spread over [-6, 6]^3.
	std::vector<Vec3> scatteredPoints(int count)
	{
		std::vector<Vec3> points;
		for (int i = 0; i < count; ++i)
		{
			const float f = static_cast<float>(i);
			points.emplace_back(std::sin(f * 1.37f + 0.2f) * 6.0f, std::sin(f * 2.11f + 1.3f) * 6.0f, std::sin(f * 0.73f + 2.9f) * 6.0f);
		}
		return points;
	}

	// The triangle lies in the plane z = 0: a at the origin, b up the Y axis, c along X.
	constexpr Triangle xyTriangle()
	{
		return Triangle(Vec3(0, 0, 0), Vec3(0, 4, 0), Vec3(4, 0, 0));
	}

	// Brute force: the smallest squared distance from p to a dense grid of points of the triangle.
	float bruteForceSquaredDistance(const Triangle& t, const Vec3& p)
	{
		constexpr int steps = 150;
		float best = std::numeric_limits<float>::max();
		for (int i = 0; i <= steps; ++i)
			for (int j = 0; i + j <= steps; ++j)
			{
				const float u = static_cast<float>(i) / steps;
				const float v = static_cast<float>(j) / steps;
				const Vec3 q = t.a + (t.b - t.a) * u + (t.c - t.a) * v;
				const float d = (p - q).squaredLength();
				best = d < best ? d : best;
			}
		return best;
	}

	// Brute force: the smallest distance between two segments, sampled densely.
	float bruteForceDistance(const Segment& s1, const Segment& s2)
	{
		constexpr int steps = 400;
		float best = std::numeric_limits<float>::max();
		for (int i = 0; i <= steps; ++i)
			for (int j = 0; j <= steps; ++j)
			{
				const float d = (s1.at(static_cast<float>(i) / steps) - s2.at(static_cast<float>(j) / steps)).squaredLength();
				best = d < best ? d : best;
			}
		return std::sqrt(best);
	}

	// Is q on the segment (up to rounding)?
	bool onSegment(const Segment& s, const Vec3& q)
	{
		const float l = s.length();
		return std::abs((q - s.start).length() + (s.end - q).length() - l) < 1e-3f;
	}
}

// No square root for these: constexpr.
static_assert(closestPoint(Segment(Vec3(0, 0, 0), Vec3(4, 0, 0)), Vec3(1, 3, 0)) == Vec3(1, 0, 0));
static_assert(closestPoint(Plane(Vec3(0, 1, 0), -2.0f), Vec3(5, 7, 5)) == Vec3(5, 2, 5));
static_assert(closestPoint(AABB(Vec3(0, 0, 0), Vec3(1, 1, 1)), Vec3(2, 0.5f, -3)) == Vec3(1, 0.5f, 0));
static_assert(closestPoint(xyTriangle(), Vec3(1, 1, 5)) == Vec3(1, 1, 0));
static_assert(squaredDistance(AABB(Vec3(0, 0, 0), Vec3(1, 1, 1)), Vec3(3, 1, 1)) == 4.0f);

// =============================================================================================
// Segment
// =============================================================================================

TEST(GeometryClosestPoint, SegmentProjectionInside)
{
	const Segment s(Vec3(0, 0, 0), Vec3(4, 0, 0));
	EXPECT_TRUE(vecNear(closestPoint(s, Vec3(1, 3, 0)), Vec3(1, 0, 0)));
	EXPECT_TRUE(vecNear(closestPoint(s, Vec3(2.5f, -1, 7)), Vec3(2.5f, 0, 0)));
}

TEST(GeometryClosestPoint, SegmentClampsToItsEnds)
{
	const Segment s(Vec3(0, 0, 0), Vec3(4, 0, 0));
	EXPECT_TRUE(vecNear(closestPoint(s, Vec3(-2, 1, 0)), Vec3(0, 0, 0)));
	EXPECT_TRUE(vecNear(closestPoint(s, Vec3(7, -1, 2)), Vec3(4, 0, 0)));
}

TEST(GeometryClosestPoint, SegmentReducedToAPoint)
{
	const Segment s(Vec3(1, 2, 3), Vec3(1, 2, 3));
	EXPECT_TRUE(vecNear(closestPoint(s, Vec3(5, 5, 5)), Vec3(1, 2, 3)));
}

TEST(GeometryClosestPoint, SegmentSquaredDistance)
{
	const Segment s(Vec3(0, 0, 0), Vec3(4, 0, 0));
	EXPECT_NEAR(squaredDistance(s, Vec3(1, 3, 0)), 9.0f, 1e-5f);
	EXPECT_NEAR(squaredDistance(s, Vec3(7, 4, 0)), 25.0f, 1e-5f);	// from the end (4, 0, 0)
	EXPECT_NEAR(squaredDistance(s, Vec3(2, 0, 0)), 0.0f, 1e-6f);
}

TEST(GeometryClosestPoint, ObliqueSegment)
{
	const Segment s(Vec3(1, 1, 1), Vec3(3, 5, -1));
	for (const Vec3& p : scatteredPoints(40))
	{
		const Vec3 q = closestPoint(s, p);
		EXPECT_TRUE(onSegment(s, q)) << q << " is not on " << s;
		// p - q is perpendicular to the segment, unless q is an end.
		const bool atAnEnd = q.nearlyEqual(s.start, 1e-4f) || q.nearlyEqual(s.end, 1e-4f);
		if (!atAnEnd)
			EXPECT_NEAR((p - q).dotProduct(s.direction()), 0.0f, 1e-3f) << "p = " << p;
	}
}

// =============================================================================================
// Plane
// =============================================================================================

TEST(GeometryClosestPoint, PlaneIsTheProjection)
{
	const Plane p = Plane::fromPointNormal(Vec3(1, 1, 1), Vec3(1, 2, 3).normalisedCopy());
	for (const Vec3& point : scatteredPoints(20))
	{
		EXPECT_TRUE(vecNear(closestPoint(p, point), p.project(point), 1e-5f));
		const float d = p.signedDistance(point);
		EXPECT_NEAR(squaredDistance(p, point), d * d, 1e-3f);
	}
}

TEST(GeometryClosestPoint, PlaneDistanceIsTheSameOnBothSides)
{
	const Plane p(Vec3(0, 1, 0), -2.0f);
	EXPECT_NEAR(squaredDistance(p, Vec3(0, 5, 0)), 9.0f, 1e-5f);
	EXPECT_NEAR(squaredDistance(p, Vec3(0, -1, 0)), 9.0f, 1e-5f);
}

// =============================================================================================
// Triangle
// =============================================================================================

TEST(GeometryClosestPoint, TriangleFaceRegion)
{
	// Above the inside of the triangle: straight down onto it.
	EXPECT_TRUE(vecNear(closestPoint(xyTriangle(), Vec3(1, 1, 5)), Vec3(1, 1, 0)));
	EXPECT_TRUE(vecNear(closestPoint(xyTriangle(), Vec3(1, 2, -3)), Vec3(1, 2, 0)));
}

TEST(GeometryClosestPoint, TriangleVertexRegions)
{
	EXPECT_TRUE(vecNear(closestPoint(xyTriangle(), Vec3(-1, -1, 2)), Vec3(0, 0, 0)));	// a
	EXPECT_TRUE(vecNear(closestPoint(xyTriangle(), Vec3(-1, 6, 3)), Vec3(0, 4, 0)));	// b
	EXPECT_TRUE(vecNear(closestPoint(xyTriangle(), Vec3(6, -1, -2)), Vec3(4, 0, 0)));	// c
}

TEST(GeometryClosestPoint, TriangleEdgeRegions)
{
	EXPECT_TRUE(vecNear(closestPoint(xyTriangle(), Vec3(-2, 2, 1)), Vec3(0, 2, 0)));	// edge ab
	EXPECT_TRUE(vecNear(closestPoint(xyTriangle(), Vec3(2, -3, 0)), Vec3(2, 0, 0)));	// edge ac
	EXPECT_TRUE(vecNear(closestPoint(xyTriangle(), Vec3(3, 3, 1)), Vec3(2, 2, 0)));	// edge bc
}

TEST(GeometryClosestPoint, TrianglePointOnTheTriangle)
{
	EXPECT_TRUE(vecNear(closestPoint(xyTriangle(), Vec3(1, 1, 0)), Vec3(1, 1, 0)));
	EXPECT_TRUE(vecNear(closestPoint(xyTriangle(), Vec3(0, 4, 0)), Vec3(0, 4, 0)));
	EXPECT_NEAR(squaredDistance(xyTriangle(), Vec3(1, 1, 0)), 0.0f, 1e-6f);
}

TEST(GeometryClosestPoint, TriangleMatchesBruteForce)
{
	// Every region, many times, on a triangle that is not aligned with anything.
	const Triangle t(Vec3(1, -2, 0.5f), Vec3(-1, 3, 2), Vec3(4, 1, -1.5f));
	for (const Vec3& p : scatteredPoints(60))
	{
		const Vec3 q = closestPoint(t, p);
		const float expected = bruteForceSquaredDistance(t, p);
		// The grid is never closer than the true closest point, and its spacing is small.
		EXPECT_LE((p - q).squaredLength(), expected + 1e-3f) << "p = " << p;
		EXPECT_NEAR(std::sqrt((p - q).squaredLength()), std::sqrt(expected), 0.05f) << "p = " << p;
		EXPECT_NEAR(squaredDistance(t, p), (p - q).squaredLength(), 1e-4f);
	}
}

TEST(GeometryClosestPoint, TriangleResultIsOnTheTrianglePlane)
{
	const Triangle t(Vec3(1, -2, 0.5f), Vec3(-1, 3, 2), Vec3(4, 1, -1.5f));
	const Plane plane = t.plane();
	for (const Vec3& p : scatteredPoints(30))
		EXPECT_NEAR(plane.signedDistance(closestPoint(t, p)), 0.0f, 1e-4f) << "p = " << p;
}

// =============================================================================================
// Sphere
// =============================================================================================

TEST(GeometryClosestPoint, SphereOutsideGoesToTheSurface)
{
	const Sphere s(Vec3(1, 2, 3), 2.0f);
	EXPECT_TRUE(vecNear(closestPoint(s, Vec3(1, 2, 10)), Vec3(1, 2, 5)));
	EXPECT_TRUE(vecNear(closestPoint(s, Vec3(-5, 2, 3)), Vec3(-1, 2, 3)));
	EXPECT_NEAR(squaredDistance(s, Vec3(1, 2, 10)), 25.0f, 1e-4f);
}

TEST(GeometryClosestPoint, SphereInsideIsThePointItself)
{
	// A solid ball: the point is already in it.
	const Sphere s(Vec3(1, 2, 3), 2.0f);
	EXPECT_TRUE(vecNear(closestPoint(s, Vec3(1.5f, 2, 3)), Vec3(1.5f, 2, 3)));
	EXPECT_TRUE(vecNear(closestPoint(s, Vec3(1, 2, 3)), Vec3(1, 2, 3)));	// the center: no direction needed
	EXPECT_EQ(squaredDistance(s, Vec3(1.5f, 2, 3)), 0.0f);
}

// =============================================================================================
// AABB
// =============================================================================================

TEST(GeometryClosestPoint, AABBClampsEachAxis)
{
	const AABB b(Vec3(1, 2, 3), Vec3(3, 6, 9));
	EXPECT_EQ(closestPoint(b, Vec3(0, 4, 6)), Vec3(1, 4, 6));		// face region
	EXPECT_EQ(closestPoint(b, Vec3(0, 7, 6)), Vec3(1, 6, 6));		// edge region
	EXPECT_EQ(closestPoint(b, Vec3(-5, -5, 20)), Vec3(1, 2, 9));	// corner region
}

TEST(GeometryClosestPoint, AABBInsideIsThePointItself)
{
	const AABB b(Vec3(1, 2, 3), Vec3(3, 6, 9));
	EXPECT_EQ(closestPoint(b, Vec3(2, 4, 6)), Vec3(2, 4, 6));
	EXPECT_EQ(squaredDistance(b, Vec3(2, 4, 6)), 0.0f);
}

TEST(GeometryClosestPoint, AABBSquaredDistance)
{
	const AABB b(Vec3(1, 2, 3), Vec3(3, 6, 9));
	EXPECT_EQ(squaredDistance(b, Vec3(0, 4, 6)), 1.0f);
	EXPECT_EQ(squaredDistance(b, Vec3(5, 9, 6)), 13.0f);	// 2^2 + 3^2
}

// =============================================================================================
// OBB
// =============================================================================================

TEST(GeometryClosestPoint, OBBWithoutRotationMatchesTheAABB)
{
	const OBB o(Vec3(2, 4, 6), Vec3(1, 2, 3), Quat::IDENTITY);
	const AABB b(Vec3(1, 2, 3), Vec3(3, 6, 9));
	for (const Vec3& p : scatteredPoints(30))
		EXPECT_TRUE(vecNear(closestPoint(o, p), closestPoint(b, p), 1e-4f)) << "p = " << p;
}

TEST(GeometryClosestPoint, OBBFollowsTheOrientation)
{
	// Long along its local X (half 2), turned by +90 degrees about Y: long along world Z.
	const OBB o(Vec3(0, 0, 0), Vec3(2, 1, 0.5f), Quat::fromAxisAngle(Vec3::UNIT_Y, pi / 2));
	EXPECT_TRUE(vecNear(closestPoint(o, Vec3(0, 0, 5)), Vec3(0, 0, 2)));
	EXPECT_TRUE(vecNear(closestPoint(o, Vec3(5, 0, 0)), Vec3(0.5f, 0, 0)));
	EXPECT_TRUE(vecNear(closestPoint(o, Vec3(3, 4, -6)), Vec3(0.5f, 1, -2)));	// corner region
	EXPECT_NEAR(squaredDistance(o, Vec3(5, 0, 0)), 4.5f * 4.5f, 1e-4f);
}

TEST(GeometryClosestPoint, OBBResultIsInsideTheBox)
{
	const OBB o(Vec3(1, 2, 3), Vec3(2, 1, 0.5f), Quat::fromAxisAngle(Vec3(1, 2, 3).normalisedCopy(), 0.8f));
	for (const Vec3& p : scatteredPoints(40))
	{
		const Vec3 q = closestPoint(o, p);
		// Pulled toward the center by a hair, for rounding.
		EXPECT_TRUE(o.contains(o.center + (q - o.center) * (1.0f - 1e-4f))) << q << " is outside";
		if (o.contains(p))
			EXPECT_TRUE(vecNear(q, p, 1e-4f));
	}
}

// =============================================================================================
// Capsule
// =============================================================================================

TEST(GeometryClosestPoint, CapsuleCylinderPart)
{
	const Capsule c(Vec3(0, 0, 0), Vec3(0, 4, 0), 1.0f);
	EXPECT_TRUE(vecNear(closestPoint(c, Vec3(5, 2, 0)), Vec3(1, 2, 0)));
	EXPECT_NEAR(squaredDistance(c, Vec3(5, 2, 0)), 16.0f, 1e-4f);
}

TEST(GeometryClosestPoint, CapsuleCaps)
{
	const Capsule c(Vec3(0, 0, 0), Vec3(0, 4, 0), 1.0f);
	EXPECT_TRUE(vecNear(closestPoint(c, Vec3(0, 10, 0)), Vec3(0, 5, 0)));
	EXPECT_TRUE(vecNear(closestPoint(c, Vec3(0, -3, 0)), Vec3(0, -1, 0)));
	// Diagonally above the top end: toward the end point, not straight sideways.
	const Vec3 dir = Vec3(1, 1, 0).normalisedCopy();
	EXPECT_TRUE(vecNear(closestPoint(c, Vec3(0, 4, 0) + dir * 3.0f), Vec3(0, 4, 0) + dir));
}

TEST(GeometryClosestPoint, CapsuleInsideIsThePointItself)
{
	const Capsule c(Vec3(0, 0, 0), Vec3(0, 4, 0), 1.0f);
	EXPECT_TRUE(vecNear(closestPoint(c, Vec3(0.5f, 2, 0)), Vec3(0.5f, 2, 0)));
	EXPECT_TRUE(vecNear(closestPoint(c, Vec3(0, 2, 0)), Vec3(0, 2, 0)));	// on the axis: no direction needed
	EXPECT_EQ(squaredDistance(c, Vec3(0.5f, 2, 0)), 0.0f);
}

// =============================================================================================
// closestPoints(Segment, Segment)
// =============================================================================================

TEST(GeometryClosestPoints, CrossingSegmentsAtDifferentHeights)
{
	// One along X at z = 0, one along Y at z = 3: closest where they cross, seen from above.
	const auto r = closestPoints(Segment(Vec3(-2, 0, 0), Vec3(2, 0, 0)), Segment(Vec3(0, -2, 3), Vec3(0, 2, 3)));
	EXPECT_TRUE(vecNear(r.first, Vec3(0, 0, 0)));
	EXPECT_TRUE(vecNear(r.second, Vec3(0, 0, 3)));
}

TEST(GeometryClosestPoints, TheFirstPointIsOnTheFirstSegment)
{
	// The order of the arguments is the order of the results.
	const Segment s1(Vec3(-2, 0, 0), Vec3(2, 0, 0));
	const Segment s2(Vec3(0, -2, 3), Vec3(0, 2, 3));
	const auto r = closestPoints(s2, s1);
	EXPECT_TRUE(vecNear(r.first, Vec3(0, 0, 3)));
	EXPECT_TRUE(vecNear(r.second, Vec3(0, 0, 0)));
}

TEST(GeometryClosestPoints, ClosestBeyondAnEndIsClamped)
{
	// The infinite lines meet at x = 5, beyond the end of the first segment.
	const auto r = closestPoints(Segment(Vec3(0, 0, 0), Vec3(2, 0, 0)), Segment(Vec3(5, -2, 1), Vec3(5, 2, 1)));
	EXPECT_TRUE(vecNear(r.first, Vec3(2, 0, 0)));
	EXPECT_TRUE(vecNear(r.second, Vec3(5, 0, 1)));
}

TEST(GeometryClosestPoints, BothClamped)
{
	const auto r = closestPoints(Segment(Vec3(0, 0, 0), Vec3(1, 0, 0)), Segment(Vec3(3, 1, 0), Vec3(3, 5, 0)));
	EXPECT_TRUE(vecNear(r.first, Vec3(1, 0, 0)));
	EXPECT_TRUE(vecNear(r.second, Vec3(3, 1, 0)));
}

TEST(GeometryClosestPoints, ParallelSegmentsGiveTheRightDistance)
{
	// Parallel: many pairs are equally close. Any of them will do, but the distance is fixed.
	const Segment s1(Vec3(0, 0, 0), Vec3(4, 0, 0));
	const Segment s2(Vec3(2, 3, 0), Vec3(6, 3, 0));
	const auto r = closestPoints(s1, s2);
	EXPECT_NEAR((r.first - r.second).length(), 3.0f, 1e-5f);
	EXPECT_TRUE(onSegment(s1, r.first));
	EXPECT_TRUE(onSegment(s2, r.second));
}

TEST(GeometryClosestPoints, ParallelSegmentsThatDoNotOverlap)
{
	const auto r = closestPoints(Segment(Vec3(0, 0, 0), Vec3(1, 0, 0)), Segment(Vec3(4, 4, 0), Vec3(6, 4, 0)));
	EXPECT_TRUE(vecNear(r.first, Vec3(1, 0, 0)));
	EXPECT_TRUE(vecNear(r.second, Vec3(4, 4, 0)));
}

TEST(GeometryClosestPoints, SegmentsReducedToPoints)
{
	const Segment point1(Vec3(1, 2, 3), Vec3(1, 2, 3));
	const Segment point2(Vec3(4, 6, 3), Vec3(4, 6, 3));
	const Segment line(Vec3(0, 0, 0), Vec3(4, 0, 0));

	auto r = closestPoints(point1, point2);
	EXPECT_TRUE(vecNear(r.first, Vec3(1, 2, 3)));
	EXPECT_TRUE(vecNear(r.second, Vec3(4, 6, 3)));

	r = closestPoints(point1, line);
	EXPECT_TRUE(vecNear(r.first, Vec3(1, 2, 3)));
	EXPECT_TRUE(vecNear(r.second, Vec3(1, 0, 0)));

	r = closestPoints(line, point1);
	EXPECT_TRUE(vecNear(r.first, Vec3(1, 0, 0)));
	EXPECT_TRUE(vecNear(r.second, Vec3(1, 2, 3)));
}

TEST(GeometryClosestPoints, IntersectingSegmentsMeet)
{
	const auto r = closestPoints(Segment(Vec3(0, 0, 0), Vec3(4, 4, 0)), Segment(Vec3(0, 4, 0), Vec3(4, 0, 0)));
	EXPECT_TRUE(vecNear(r.first, Vec3(2, 2, 0)));
	EXPECT_TRUE(vecNear(r.second, Vec3(2, 2, 0)));
}

TEST(GeometryClosestPoints, MatchesBruteForce)
{
	const std::vector<Vec3> p = scatteredPoints(40);
	for (std::size_t i = 0; i + 3 < p.size(); i += 4)
	{
		const Segment s1(p[i], p[i + 1]);
		const Segment s2(p[i + 2], p[i + 3]);
		const auto r = closestPoints(s1, s2);

		EXPECT_TRUE(onSegment(s1, r.first)) << s1 << ", " << s2;
		EXPECT_TRUE(onSegment(s2, r.second)) << s1 << ", " << s2;
		const float distance = (r.first - r.second).length();
		EXPECT_LE(distance, bruteForceDistance(s1, s2) + 1e-3f) << s1 << ", " << s2;
		EXPECT_NEAR(distance, bruteForceDistance(s1, s2), 0.05f) << s1 << ", " << s2;
	}
}

TEST(GeometryClosestPoints, IsSymmetric)
{
	const std::vector<Vec3> p = scatteredPoints(40);
	for (std::size_t i = 0; i + 3 < p.size(); i += 4)
	{
		const Segment s1(p[i], p[i + 1]);
		const Segment s2(p[i + 2], p[i + 3]);
		const auto a = closestPoints(s1, s2);
		const auto b = closestPoints(s2, s1);
		EXPECT_NEAR((a.first - a.second).length(), (b.first - b.second).length(), 1e-4f);
	}
}
