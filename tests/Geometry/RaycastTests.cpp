#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <type_traits>

#include "Geometry/AABB.h"
#include "Geometry/Capsule.h"
#include "Geometry/Intersection.h"
#include "Geometry/OBB.h"
#include "Geometry/Plane.h"
#include "Geometry/Quad.h"
#include "Geometry/Ray.h"
#include "Geometry/Sphere.h"
#include "Geometry/Triangle.h"
#include "GeometryTestHelpers.h"
#include "Math/Quaternion.h"

// ADR-0010, step 5: raycasts, in Geometry/Intersection.h.
//
//   std::optional<float> raycast(const Ray&, const Shape&)
//     for Plane, Triangle, Quad, Sphere, AABB, OBB, Capsule
//
// The result is t: the hit point is ray.at(t), and t is a distance since the direction is unit.
// Conventions (ADR-0010, section 3):
//   - only t >= 0: a shape behind the ray is not hit;
//   - a ray that starts inside a volume (sphere, box, capsule) hits it at t = 0;
//   - triangles and quads are two-sided;
//   - a ray parallel to a plane, or a degenerate triangle, gives std::nullopt, never a NaN.

namespace {
	using lattice::geometry::AABB;
	using lattice::geometry::Capsule;
	using lattice::geometry::OBB;
	using lattice::geometry::Plane;
	using lattice::geometry::Quad;
	using lattice::geometry::Ray;
	using lattice::geometry::Sphere;
	using lattice::geometry::Triangle;
	using lattice::geometry::closestPoint;
	using lattice::geometry::raycast;
	using lattice::geometry::test::vecNear;
	using lattice::math::Quat;
	using lattice::math::Vec3;

	constexpr float pi = std::numbers::pi_v<float>;

	Ray rayFromTo(const Vec3& from, const Vec3& to)
	{
		return Ray(from, (to - from).normalisedCopy());
	}

	::testing::AssertionResult hitsAt(const std::optional<float>& hit, float expected, float epsilon = 1e-4f)
	{
		if (!hit)
			return ::testing::AssertionFailure() << "no hit, expected t = " << expected;
		if (std::abs(*hit - expected) > epsilon)
			return ::testing::AssertionFailure() << "t = " << *hit << ", expected " << expected;
		return ::testing::AssertionSuccess();
	}

	float wave(int i, float frequency, float phase)
	{
		return std::sin(static_cast<float>(i) * frequency + phase);
	}

	// Rays from all around, aimed near the origin: some hit a shape there, some miss it.
	Ray someRay(int i)
	{
		const Vec3 origin = Vec3(wave(i, 1.3f, 0.1f), wave(i, 2.1f, 0.7f), wave(i, 0.9f, 1.9f) + 0.2f).normalisedCopy() * 8.0f;
		const Vec3 target(wave(i, 1.7f, 0.3f) * 2.5f, wave(i, 2.9f, 1.1f) * 2.5f, wave(i, 0.6f, 2.2f) * 2.5f);
		return rayFromTo(origin, target);
	}

	// Brute force for volumes: march along the ray and return the first t inside.
	template<typename Shape>
	std::optional<float> marched(const Ray& r, const Shape& shape, float step = 0.002f, float maxT = 20.0f)
	{
		for (float t = 0.0f; t <= maxT; t += step)
			if (shape.contains(r.at(t)))
				return t;
		return std::nullopt;
	}

	// Compares a raycast with the marched answer. Rays that only graze the shape (a hit the
	// march may miss between two steps) are skipped by looking a little on each side.
	template<typename Shape>
	void expectMatchesMarching(const Shape& shape, const std::string& name)
	{
		int hits = 0;
		int misses = 0;
		for (int i = 0; i < 40; ++i)
		{
			const Ray r = someRay(i);
			const std::optional<float> expected = marched(r, shape);
			const std::optional<float> actual = raycast(r, shape);
			if (expected)
			{
				ASSERT_TRUE(actual.has_value()) << name << ", ray " << i << ": expected a hit at " << *expected;
				EXPECT_NEAR(*actual, *expected, 0.01f) << name << ", ray " << i;
				++hits;
			}
			else if (!actual)
				++misses;
			else
			{
				// The raycast hit, the march did not: only acceptable for a grazing hit, where the
				// ray is already out again a little further on.
				EXPECT_FALSE(shape.contains(r.at(*actual + 0.05f)))
					<< name << ", ray " << i << ": hit at " << *actual << " not found by marching";
			}
		}
		EXPECT_GE(hits, 5) << name;		// both outcomes must be exercised
		EXPECT_GE(misses, 5) << name;
	}
}

static_assert(std::is_same_v<decltype(raycast(Ray(), Sphere())), std::optional<float>>);

// No square root: constexpr.
static_assert(*raycast(Ray(Vec3(0, 5, 0), Vec3(0, -1, 0)), Plane()) == 5.0f);
static_assert(*raycast(Ray(Vec3(0, 0, -5), Vec3(0, 0, 1)), AABB(Vec3(-1, -1, -1), Vec3(1, 1, 1))) == 4.0f);
static_assert(!raycast(Ray(Vec3(0, 0, -5), Vec3(0, 0, -1)), AABB(Vec3(-1, -1, -1), Vec3(1, 1, 1))).has_value());

// =============================================================================================
// Plane
// =============================================================================================

TEST(GeometryRaycast, PlaneFromTheFront)
{
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(1, 5, 2), Vec3(0, -1, 0)), Plane()), 5.0f));
}

TEST(GeometryRaycast, PlaneFromBehind)
{
	// A plane is a surface: it is hit from either side.
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(1, -3, 2), Vec3(0, 1, 0)), Plane()), 3.0f));
}

TEST(GeometryRaycast, PlaneAtAnAngle)
{
	// 45 degrees down from y = 2: t = 2 * sqrt(2).
	const Ray r(Vec3(0, 2, 0), Vec3(1, -1, 0).normalisedCopy());
	EXPECT_TRUE(hitsAt(raycast(r, Plane()), 2.0f * std::sqrt(2.0f)));
	EXPECT_TRUE(vecNear(r.at(*raycast(r, Plane())), Vec3(2, 0, 0)));
}

TEST(GeometryRaycast, PlaneMissed)
{
	EXPECT_FALSE(raycast(Ray(Vec3(0, 5, 0), Vec3(0, 1, 0)), Plane()).has_value());	// pointing away
	EXPECT_FALSE(raycast(Ray(Vec3(0, 5, 0), Vec3(1, 0, 0)), Plane()).has_value());	// parallel
	EXPECT_FALSE(raycast(Ray(Vec3(0, 0, 0), Vec3(1, 0, 0)), Plane()).has_value());	// parallel, in the plane
}

TEST(GeometryRaycast, PlaneStartingOnIt)
{
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(3, 0, 3), Vec3(0, 1, 0)), Plane()), 0.0f));
}

// =============================================================================================
// Triangle (Moller-Trumbore)
// =============================================================================================

namespace {
	// In the plane z = 0, facing -Z (clockwise seen from -Z).
	constexpr Triangle xyTriangle()
	{
		return Triangle(Vec3(0, 0, 0), Vec3(0, 4, 0), Vec3(4, 0, 0));
	}
}

static_assert(*raycast(Ray(Vec3(1, 1, -5), Vec3(0, 0, 1)), xyTriangle()) == 5.0f);

TEST(GeometryRaycast, TriangleFromTheFront)
{
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(1, 1, -5), Vec3(0, 0, 1)), xyTriangle()), 5.0f));
}

TEST(GeometryRaycast, TriangleIsTwoSided)
{
	// From behind (+Z side): picking must still find it.
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(1, 1, 3), Vec3(0, 0, -1)), xyTriangle()), 3.0f));
}

TEST(GeometryRaycast, TriangleMissedBesideAnEdge)
{
	EXPECT_FALSE(raycast(Ray(Vec3(3, 3, -5), Vec3(0, 0, 1)), xyTriangle()).has_value());	// past edge bc
	EXPECT_FALSE(raycast(Ray(Vec3(-0.1f, 2, -5), Vec3(0, 0, 1)), xyTriangle()).has_value());	// past edge ab
	EXPECT_FALSE(raycast(Ray(Vec3(2, -0.1f, -5), Vec3(0, 0, 1)), xyTriangle()).has_value());	// past edge ac
}

TEST(GeometryRaycast, TriangleEdgesAndVerticesAreHit)
{
	// Closed: a ray through an edge or a vertex hits.
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(2, 2, -5), Vec3(0, 0, 1)), xyTriangle()), 5.0f));	// on edge bc
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0, 0, -5), Vec3(0, 0, 1)), xyTriangle()), 5.0f));	// on vertex a
}

TEST(GeometryRaycast, TriangleBehindTheRay)
{
	EXPECT_FALSE(raycast(Ray(Vec3(1, 1, -5), Vec3(0, 0, -1)), xyTriangle()).has_value());
}

TEST(GeometryRaycast, TriangleParallelOrDegenerate)
{
	EXPECT_FALSE(raycast(Ray(Vec3(-1, 1, 0), Vec3(1, 0, 0)), xyTriangle()).has_value());	// in its plane
	EXPECT_FALSE(raycast(Ray(Vec3(1, 1, -5), Vec3(1, 0, 0)), xyTriangle()).has_value());	// parallel above
	const Triangle flat(Vec3(0, 0, 0), Vec3(1, 1, 0), Vec3(2, 2, 0));
	EXPECT_FALSE(raycast(Ray(Vec3(1, 1, -5), Vec3(0, 0, 1)), flat).has_value());
}

TEST(GeometryRaycast, TriangleHitPointIsOnTheTriangle)
{
	const Triangle t(Vec3(1, -2, 0.5f), Vec3(-1, 3, 2), Vec3(4, 1, -1.5f));
	int hits = 0;
	for (int i = 0; i < 60; ++i)
	{
		const Ray r = someRay(i);
		const std::optional<float> hit = raycast(r, t);
		if (!hit)
			continue;
		++hits;
		const Vec3 p = r.at(*hit);
		EXPECT_TRUE(vecNear(closestPoint(t, p), p, 1e-3f)) << "ray " << i;
	}
	EXPECT_GE(hits, 5);
}

TEST(GeometryRaycast, TriangleObliqueRay)
{
	const Ray r = rayFromTo(Vec3(-3, 5, -4), Vec3(1, 1, 0));
	const std::optional<float> hit = raycast(r, xyTriangle());
	ASSERT_TRUE(hit.has_value());
	EXPECT_TRUE(vecNear(r.at(*hit), Vec3(1, 1, 0), 1e-4f));
}

// =============================================================================================
// Quad
// =============================================================================================

namespace {
	// 4 wide (X), 2 high (Y), centred on (1, 2, 3), facing +Z.
	Quad facingPlusZ()
	{
		return Quad(Vec3(1, 2, 3), Vec3(2, 0, 0), Vec3(0, 1, 0));
	}
}

TEST(GeometryRaycast, QuadFromBothSides)
{
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(2, 2.5f, 10), Vec3(0, 0, -1)), facingPlusZ()), 7.0f));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(2, 2.5f, -1), Vec3(0, 0, 1)), facingPlusZ()), 4.0f));
}

TEST(GeometryRaycast, QuadMissedBesideIt)
{
	EXPECT_FALSE(raycast(Ray(Vec3(3.1f, 2, 10), Vec3(0, 0, -1)), facingPlusZ()).has_value());	// x > 1 + 2
	EXPECT_FALSE(raycast(Ray(Vec3(1, 3.1f, 10), Vec3(0, 0, -1)), facingPlusZ()).has_value());	// y > 2 + 1
	EXPECT_FALSE(raycast(Ray(Vec3(1, 2, 10), Vec3(0, 0, 1)), facingPlusZ()).has_value());		// pointing away
	EXPECT_FALSE(raycast(Ray(Vec3(1, 2, 10), Vec3(1, 0, 0)), facingPlusZ()).has_value());		// parallel
}

TEST(GeometryRaycast, QuadEdgesAreHit)
{
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(3, 2, 10), Vec3(0, 0, -1)), facingPlusZ()), 7.0f));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(-1, 1, 10), Vec3(0, 0, -1)), facingPlusZ()), 7.0f));	// a corner
}

TEST(GeometryRaycast, QuadMatchesItsTwoTriangles)
{
	const Quad q(Vec3(-1, 0.5f, 0.5f), Vec3(1, 1, 0), Vec3(-0.5f, 0.5f, 2));
	const auto c = q.corners();
	const Triangle t1(c[0], c[1], c[2]);
	const Triangle t2(c[0], c[2], c[3]);
	for (int i = 0; i < 60; ++i)
	{
		const Ray r = someRay(i);
		const std::optional<float> h1 = raycast(r, t1);
		const std::optional<float> h2 = raycast(r, t2);
		const std::optional<float> hq = raycast(r, q);
		EXPECT_EQ(hq.has_value(), h1.has_value() || h2.has_value()) << "ray " << i;
		if (hq)
			EXPECT_NEAR(*hq, h1 ? *h1 : *h2, 1e-3f) << "ray " << i;
	}
}

// =============================================================================================
// Sphere
// =============================================================================================

TEST(GeometryRaycast, SphereFromOutside)
{
	const Sphere s(Vec3(0, 0, 5), 1.0f);
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0, 0, 0), Vec3(0, 0, 1)), s), 4.0f));
	// Off-center: the chord at distance 0.6 from the center starts 0.8 before it.
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0.6f, 0, 0), Vec3(0, 0, 1)), s), 4.2f));
}

TEST(GeometryRaycast, SphereTangentCounts)
{
	const Sphere s(Vec3(0, 0, 5), 1.0f);
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(1, 0, 0), Vec3(0, 0, 1)), s), 5.0f, 1e-3f));
	EXPECT_FALSE(raycast(Ray(Vec3(1.01f, 0, 0), Vec3(0, 0, 1)), s).has_value());
}

TEST(GeometryRaycast, SphereStartingInside)
{
	// ADR-0010, Consequences: a ray starting inside a sphere hits it at t = 0.
	const Sphere s(Vec3(0, 0, 5), 1.0f);
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0, 0, 5), Vec3(0, 0, 1)), s), 0.0f));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0.5f, 0, 5), Vec3(1, 0, 0)), s), 0.0f));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0, 0, 4), Vec3(0, 0, -1)), s), 0.0f));	// on the surface, leaving
}

TEST(GeometryRaycast, SphereBehindTheRay)
{
	EXPECT_FALSE(raycast(Ray(Vec3(0, 0, 0), Vec3(0, 0, -1)), Sphere(Vec3(0, 0, 5), 1.0f)).has_value());
}

TEST(GeometryRaycast, SphereMatchesMarching)
{
	expectMatchesMarching(Sphere(Vec3(0.5f, -0.3f, 0.2f), 1.5f), "sphere");
}

// =============================================================================================
// AABB (slab method)
// =============================================================================================

TEST(GeometryRaycast, AABBFaces)
{
	const AABB b(Vec3(-1, -1, -1), Vec3(1, 1, 1));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0, 0, -5), Vec3(0, 0, 1)), b), 4.0f));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(5, 0.5f, 0), Vec3(-1, 0, 0)), b), 4.0f));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0, -7, 0.9f), Vec3(0, 1, 0)), b), 6.0f));
}

TEST(GeometryRaycast, AABBDiagonal)
{
	// Through the corner region: enters by the face reached last.
	const Ray r = rayFromTo(Vec3(-3, -2, -5), Vec3(0, 0, 0));
	const std::optional<float> hit = raycast(r, AABB(Vec3(-1, -1, -1), Vec3(1, 1, 1)));
	ASSERT_TRUE(hit.has_value());
	const Vec3 p = r.at(*hit);
	EXPECT_NEAR(p.z, -1.0f, 1e-4f);	// the z face: z is the longest way in
}

TEST(GeometryRaycast, AABBStartingInside)
{
	const AABB b(Vec3(-1, -1, -1), Vec3(1, 1, 1));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0, 0, 0), Vec3(0, 0, 1)), b), 0.0f));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(1, 0, 0), Vec3(1, 0, 0)), b), 0.0f));	// on a face, leaving
}

TEST(GeometryRaycast, AABBParallelToASlab)
{
	// The direction has a zero component: the slab test must not divide by zero into a NaN.
	const AABB b(Vec3(-1, -1, -1), Vec3(1, 1, 1));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(-5, 0.5f, 0.5f), Vec3(1, 0, 0)), b), 4.0f));
	EXPECT_FALSE(raycast(Ray(Vec3(-5, 1.5f, 0.5f), Vec3(1, 0, 0)), b).has_value());
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(-5, 1, 0.5f), Vec3(1, 0, 0)), b), 4.0f));	// along a face
}

TEST(GeometryRaycast, AABBMissedOrBehind)
{
	const AABB b(Vec3(-1, -1, -1), Vec3(1, 1, 1));
	EXPECT_FALSE(raycast(Ray(Vec3(0, 0, -5), Vec3(0, 0, -1)), b).has_value());
	EXPECT_FALSE(raycast(rayFromTo(Vec3(-5, 0, -5), Vec3(0, 3, 0)), b).has_value());
}

TEST(GeometryRaycast, AABBMatchesMarching)
{
	expectMatchesMarching(AABB(Vec3(-1, -0.5f, -1.5f), Vec3(1.5f, 1, 0.5f)), "AABB");
}

// =============================================================================================
// OBB (slabs in the box's own frame)
// =============================================================================================

TEST(GeometryRaycast, OBBWithoutRotationMatchesTheAABB)
{
	const OBB o(Vec3(0.25f, 0.25f, -0.5f), Vec3(1.25f, 0.75f, 1), Quat::IDENTITY);
	const AABB b(Vec3(-1, -0.5f, -1.5f), Vec3(1.5f, 1, 0.5f));
	for (int i = 0; i < 40; ++i)
	{
		const Ray r = someRay(i);
		const std::optional<float> ho = raycast(r, o);
		const std::optional<float> hb = raycast(r, b);
		EXPECT_EQ(ho.has_value(), hb.has_value()) << "ray " << i;
		if (ho && hb)
			EXPECT_NEAR(*ho, *hb, 1e-4f) << "ray " << i;
	}
}

TEST(GeometryRaycast, OBBFollowsTheOrientation)
{
	// Long along world Z once turned: half extents 0.5 on X, 1 on Y, 2 on Z.
	const OBB o(Vec3(0, 0, 0), Vec3(2, 1, 0.5f), Quat::fromAxisAngle(Vec3::UNIT_Y, pi / 2));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0, 0, -5), Vec3(0, 0, 1)), o), 3.0f));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(-5, 0, 1.5f), Vec3(1, 0, 0)), o), 4.5f));
	EXPECT_FALSE(raycast(Ray(Vec3(-5, 0, 2.1f), Vec3(1, 0, 0)), o).has_value());
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0, 0, 0), Vec3(1, 0, 0)), o), 0.0f));	// from inside
}

TEST(GeometryRaycast, OBBMatchesMarching)
{
	expectMatchesMarching(OBB(Vec3(0.3f, -0.2f, 0.1f), Vec3(1.5f, 0.8f, 1.1f),
		Quat::fromAxisAngle(Vec3(1, 2, 3).normalisedCopy(), 0.8f)), "OBB");
}

// =============================================================================================
// Capsule
// =============================================================================================

TEST(GeometryRaycast, CapsuleSide)
{
	const Capsule c(Vec3(0, 0, 0), Vec3(0, 4, 0), 1.0f);
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(-5, 2, 0), Vec3(1, 0, 0)), c), 4.0f));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(-5, 2, 0.6f), Vec3(1, 0, 0)), c), 4.2f));	// chord at 0.6
}

TEST(GeometryRaycast, CapsuleCaps)
{
	const Capsule c(Vec3(0, 0, 0), Vec3(0, 4, 0), 1.0f);
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0, 10, 0), Vec3(0, -1, 0)), c), 5.0f));	// along the axis, top
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0, -6, 0), Vec3(0, 1, 0)), c), 5.0f));	// along the axis, bottom
	// Horizontally above the top end, at height 4.6: through the cap only, at distance 0.8 from x = 0.
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(-5, 4.6f, 0), Vec3(1, 0, 0)), c), 4.2f));
	EXPECT_FALSE(raycast(Ray(Vec3(-5, 5.1f, 0), Vec3(1, 0, 0)), c).has_value());
}

TEST(GeometryRaycast, CapsuleStartingInside)
{
	const Capsule c(Vec3(0, 0, 0), Vec3(0, 4, 0), 1.0f);
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0, 2, 0), Vec3(1, 0, 0)), c), 0.0f));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0, 4.5f, 0), Vec3(0, 1, 0)), c), 0.0f));	// in a cap
}

TEST(GeometryRaycast, CapsuleMissedOrBehind)
{
	const Capsule c(Vec3(0, 0, 0), Vec3(0, 4, 0), 1.0f);
	EXPECT_FALSE(raycast(Ray(Vec3(-5, 2, 1.1f), Vec3(1, 0, 0)), c).has_value());
	EXPECT_FALSE(raycast(Ray(Vec3(-5, 2, 0), Vec3(-1, 0, 0)), c).has_value());
	EXPECT_FALSE(raycast(Ray(Vec3(2, -5, 0), Vec3(0, 1, 0)), c).has_value());	// parallel to the axis, outside
}

TEST(GeometryRaycast, DegenerateCapsuleIsASphere)
{
	const Capsule c(Vec3(0, 0, 5), Vec3(0, 0, 5), 1.0f);
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0, 0, 0), Vec3(0, 0, 1)), c), 4.0f));
	EXPECT_TRUE(hitsAt(raycast(Ray(Vec3(0.6f, 0, 0), Vec3(0, 0, 1)), c), 4.2f));
}

TEST(GeometryRaycast, CapsuleMatchesMarching)
{
	expectMatchesMarching(Capsule(Vec3(-1, -0.5f, 0.3f), Vec3(1.2f, 1, -0.4f), 0.8f), "capsule");
}
