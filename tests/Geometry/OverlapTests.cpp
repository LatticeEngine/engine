#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <string>
#include <type_traits>
#include <vector>

#include "Geometry/AABB.h"
#include "Geometry/Capsule.h"
#include "Geometry/Frustum.h"
#include "Geometry/Intersection.h"
#include "Geometry/OBB.h"
#include "Geometry/Plane.h"
#include "Geometry/Sphere.h"
#include "Geometry/Triangle.h"
#include "Math/Matrix.h"
#include "Math/Quaternion.h"

// ADR-0010, step 4: overlap tests, classify against a plane, frustum culling. In Geometry/Intersection.h.
//
//   bool intersects(const A&, const B&)   for the pairs of section 5, in BOTH orders
//   Side classify(const Plane&, shape)    Side::Front, Side::Back or Side::Intersecting
//   bool intersects(const Frustum&, shape) for Sphere, AABB, OBB: conservative
//
// Closed shapes (section 3): touching counts as intersecting, for classify too.

namespace {
	using lattice::geometry::AABB;
	using lattice::geometry::Capsule;
	using lattice::geometry::Frustum;
	using lattice::geometry::OBB;
	using lattice::geometry::Plane;
	using lattice::geometry::Side;
	using lattice::geometry::Sphere;
	using lattice::geometry::Triangle;
	using lattice::geometry::classify;
	using lattice::geometry::intersects;
	using lattice::geometry::squaredDistance;
	using lattice::math::Mat4;
	using lattice::math::Quat;
	using lattice::math::Vec3;

	constexpr float pi = std::numbers::pi_v<float>;

	// Every pair is checked in both orders (ADR-0010, Consequences).
	template<typename A, typename B>
	void expectOverlap(const A& a, const B& b, bool expected, const std::string& what)
	{
		EXPECT_EQ(intersects(a, b), expected) << what;
		EXPECT_EQ(intersects(b, a), expected) << what << " (arguments swapped)";
	}

	// Deterministic pseudo-random value in [-1, 1].
	float wave(int i, float frequency, float phase)
	{
		return std::sin(static_cast<float>(i) * frequency + phase);
	}

	OBB someOBB(int i)
	{
		const Vec3 center(wave(i, 1.3f, 0.1f) * 2.5f, wave(i, 2.1f, 0.7f) * 2.5f, wave(i, 0.9f, 1.9f) * 2.5f);
		const Vec3 half(0.4f + 0.8f * std::abs(wave(i, 1.7f, 0.3f)), 0.4f + 0.8f * std::abs(wave(i, 2.9f, 1.1f)),
			0.4f + 0.8f * std::abs(wave(i, 0.6f, 2.2f)));
		const Vec3 axis = Vec3(wave(i, 1.1f, 0.5f), wave(i, 2.3f, 1.5f), wave(i, 3.1f, 2.5f) + 1.5f).normalisedCopy();
		return OBB(center, half, Quat::fromAxisAngle(axis, wave(i, 0.7f, 0.4f) * pi));
	}

	// Points spread over the surface and the inside of an OBB.
	std::vector<Vec3> samplesOf(const OBB& b, int steps = 12)
	{
		std::vector<Vec3> points;
		const std::array<Vec3, 3> axes = b.axes();
		for (int i = 0; i <= steps; ++i)
			for (int j = 0; j <= steps; ++j)
				for (int k = 0; k <= steps; ++k)
				{
					const float u = 2.0f * static_cast<float>(i) / steps - 1.0f;
					const float v = 2.0f * static_cast<float>(j) / steps - 1.0f;
					const float w = 2.0f * static_cast<float>(k) / steps - 1.0f;
					points.push_back(b.center + axes[0] * (u * b.halfExtents.x) + axes[1] * (v * b.halfExtents.y)
						+ axes[2] * (w * b.halfExtents.z));
				}
		return points;
	}

	std::vector<Vec3> samplesOf(const Triangle& t, int steps = 60)
	{
		std::vector<Vec3> points;
		for (int i = 0; i <= steps; ++i)
			for (int j = 0; i + j <= steps; ++j)
				points.push_back(t.a + (t.b - t.a) * (static_cast<float>(i) / steps) + (t.c - t.a) * (static_cast<float>(j) / steps));
		return points;
	}

	// Brute force against a box: is a sample inside, and how far is the closest sample?
	struct SampledOverlap {
		bool sampleInside = false;
		float closestDistance = std::numeric_limits<float>::max();
	};

	template<typename Box>
	SampledOverlap sample(const std::vector<Vec3>& points, const Box& box)
	{
		SampledOverlap r;
		for (const Vec3& p : points)
		{
			const float d = std::sqrt(squaredDistance(box, p));
			r.sampleInside = r.sampleInside || d == 0.0f;
			r.closestDistance = d < r.closestDistance ? d : r.closestDistance;
		}
		return r;
	}

	Frustum square90()
	{
		return Frustum::fromMatrix(Mat4::perspective(pi / 2, 1.0f, 1.0f, 10.0f));
	}

	bool insideFrustum(const Frustum& f, const Vec3& p)
	{
		for (std::size_t i = 0; i < 6; ++i)
			if (f.plane(i).signedDistance(p) < 0.0f)
				return false;
		return true;
	}
}

static_assert(std::is_enum_v<Side>);
static_assert(std::is_same_v<decltype(intersects(Sphere(), Sphere())), bool>);
static_assert(std::is_same_v<decltype(classify(Plane(), Sphere())), Side>);

// No square root: constexpr.
static_assert(intersects(AABB(Vec3(0, 0, 0), Vec3(1, 1, 1)), AABB(Vec3(1, 1, 1), Vec3(2, 2, 2))));
static_assert(intersects(Sphere(Vec3(0, 0, 0), 1.0f), Sphere(Vec3(2, 0, 0), 1.0f)));

// =============================================================================================
// Sphere - Sphere
// =============================================================================================

TEST(GeometryOverlap, SphereSphere)
{
	const Sphere s(Vec3(0, 0, 0), 1.0f);
	expectOverlap(s, Sphere(Vec3(1.5f, 0, 0), 1.0f), true, "overlapping");
	expectOverlap(s, Sphere(Vec3(2, 0, 0), 1.0f), true, "touching");
	expectOverlap(s, Sphere(Vec3(2.01f, 0, 0), 1.0f), false, "apart");
	expectOverlap(s, Sphere(Vec3(0.2f, 0, 0), 0.1f), true, "one inside the other");
}

TEST(GeometryOverlap, SphereSphereDiagonal)
{
	// Distance sqrt(3) * 1.5 = 2.598 between the centers.
	const Sphere s(Vec3(0, 0, 0), 1.0f);
	expectOverlap(s, Sphere(Vec3(1.5f, 1.5f, 1.5f), 1.65f), true, "radii sum 2.65");
	expectOverlap(s, Sphere(Vec3(1.5f, 1.5f, 1.5f), 1.55f), false, "radii sum 2.55");
}

// =============================================================================================
// AABB - AABB
// =============================================================================================

TEST(GeometryOverlap, AABBAABB)
{
	const AABB a(Vec3(0, 0, 0), Vec3(2, 2, 2));
	expectOverlap(a, AABB(Vec3(1, 1, 1), Vec3(3, 3, 3)), true, "overlapping");
	expectOverlap(a, AABB(Vec3(2, 0, 0), Vec3(3, 2, 2)), true, "touching faces");
	expectOverlap(a, AABB(Vec3(2, 2, 2), Vec3(3, 3, 3)), true, "touching corners");
	expectOverlap(a, AABB(Vec3(0.5f, 0.5f, 0.5f), Vec3(1, 1, 1)), true, "one inside the other");
	expectOverlap(a, AABB(Vec3(-1, -1, -1), Vec3(3, 0.5f, 3)), true, "crossing like a slab");
}

TEST(GeometryOverlap, AABBAABBSeparatedOnASingleAxis)
{
	// Overlapping on two axes is not enough: each axis must be checked.
	const AABB a(Vec3(0, 0, 0), Vec3(2, 2, 2));
	expectOverlap(a, AABB(Vec3(2.1f, 0, 0), Vec3(3, 2, 2)), false, "apart on X");
	expectOverlap(a, AABB(Vec3(0, -3, 0), Vec3(2, -0.1f, 2)), false, "apart on Y");
	expectOverlap(a, AABB(Vec3(0, 0, 2.1f), Vec3(2, 2, 3)), false, "apart on Z");
}

// =============================================================================================
// Sphere - AABB
// =============================================================================================

TEST(GeometryOverlap, SphereAABB)
{
	const AABB b(Vec3(0, 0, 0), Vec3(1, 1, 1));
	expectOverlap(b, Sphere(Vec3(0.5f, 0.5f, 0.5f), 0.1f), true, "sphere inside");
	expectOverlap(b, Sphere(Vec3(0.5f, 0.5f, 0.5f), 5.0f), true, "box inside");
	expectOverlap(b, Sphere(Vec3(1.5f, 0.5f, 0.5f), 0.5f), true, "touching a face");
	expectOverlap(b, Sphere(Vec3(1.6f, 0.5f, 0.5f), 0.5f), false, "apart from a face");
}

TEST(GeometryOverlap, SphereAABBNearACorner)
{
	// The classic trap: within r of the box on every axis separately, but not near the corner.
	// Distance from (1.5, 1.5, 1.5) to the corner (1, 1, 1): sqrt(0.75) = 0.866.
	const AABB b(Vec3(0, 0, 0), Vec3(1, 1, 1));
	expectOverlap(b, Sphere(Vec3(1.5f, 1.5f, 1.5f), 0.8f), false, "r = 0.8");
	expectOverlap(b, Sphere(Vec3(1.5f, 1.5f, 1.5f), 0.9f), true, "r = 0.9");
}

// =============================================================================================
// OBB - OBB (separating axis theorem, 15 axes)
// =============================================================================================

TEST(GeometryOverlap, OBBOBBSimpleCases)
{
	const OBB a(Vec3(0, 0, 0), Vec3(1, 1, 1), Quat::IDENTITY);
	expectOverlap(a, OBB(Vec3(1.5f, 0, 0), Vec3(1, 1, 1), Quat::IDENTITY), true, "overlapping");
	expectOverlap(a, OBB(Vec3(2, 0, 0), Vec3(1, 1, 1), Quat::IDENTITY), true, "touching");
	expectOverlap(a, OBB(Vec3(2.1f, 0, 0), Vec3(1, 1, 1), Quat::IDENTITY), false, "apart");
	expectOverlap(a, OBB(Vec3(0, 0, 0), Vec3(0.2f, 0.2f, 0.2f), Quat::fromAxisAngle(Vec3::UNIT_Y, 0.7f)), true, "inside");
}

TEST(GeometryOverlap, OBBOBBTurnedCornerIntoAFace)
{
	// b turned by 45 degrees about Z: its corner points at a, sqrt(2) = 1.414 from its center.
	const OBB a(Vec3(0, 0, 0), Vec3(1, 1, 1), Quat::IDENTITY);
	const Quat turned = Quat::fromAxisAngle(Vec3::UNIT_Z, pi / 4);
	expectOverlap(a, OBB(Vec3(2.35f, 0, 0), Vec3(1, 1, 1), turned), true, "corner 0.06 inside");
	expectOverlap(a, OBB(Vec3(2.5f, 0, 0), Vec3(1, 1, 1), turned), false, "corner 0.09 away");
}

TEST(GeometryOverlap, OBBOBBSeparatedOnlyByAnEdgeEdgeAxis)
{
	// a: edge along X on top, b: edge along Z at the bottom. No face axis separates them:
	// only the cross product of the two edges (the Y axis) does. That is why SAT needs the
	// 9 edge-edge axes, not only the 6 face axes. The edges are sqrt(2) from each center,
	// so they meet when the centers are 2 sqrt(2) = 2.83 apart.
	const OBB a(Vec3(0, 0, 0), Vec3(1, 1, 1), Quat::fromAxisAngle(Vec3::UNIT_X, pi / 4));
	const Quat bTurn = Quat::fromAxisAngle(Vec3::UNIT_Z, pi / 4);
	expectOverlap(a, OBB(Vec3(0, 2.9f, 0), Vec3(1, 1, 1), bTurn), false, "edges 0.07 apart");
	expectOverlap(a, OBB(Vec3(0, 2.75f, 0), Vec3(1, 1, 1), bTurn), true, "edges crossing");
}

TEST(GeometryOverlap, OBBOBBParallelEdges)
{
	// Both boxes share their axes: every edge-edge cross product is zero. The test must not
	// mistake a zero axis for a separating one.
	const Quat q = Quat::fromAxisAngle(Vec3(1, 2, 3).normalisedCopy(), 0.8f);
	const OBB a(Vec3(0, 0, 0), Vec3(1, 1, 1), q);
	expectOverlap(a, OBB(q * Vec3(1.5f, 0, 0), Vec3(1, 1, 1), q), true, "overlapping");
	expectOverlap(a, OBB(q * Vec3(2.1f, 0, 0), Vec3(1, 1, 1), q), false, "apart");
}

TEST(GeometryOverlap, OBBOBBMatchesSampling)
{
	int decided = 0;
	for (int i = 0; i < 40; ++i)
	{
		const OBB a = someOBB(i);
		const OBB b = someOBB(i + 100);
		const SampledOverlap s = sample(samplesOf(a), b);
		// Only clear cases: a sample of a inside b, or every sample well away from b.
		if (s.sampleInside)
			expectOverlap(a, b, true, "pair " + std::to_string(i));
		else if (s.closestDistance > 0.2f)
			expectOverlap(a, b, false, "pair " + std::to_string(i));
		else
			continue;
		++decided;
	}
	EXPECT_GE(decided, 25);	// the sampling must decide most cases, or the test proves nothing
}

// =============================================================================================
// OBB - Sphere, OBB - AABB
// =============================================================================================

TEST(GeometryOverlap, OBBSphere)
{
	// Long along world Z once turned (half extents 2, 1, 0.5 about local X, Y, Z).
	const OBB b(Vec3(0, 0, 0), Vec3(2, 1, 0.5f), Quat::fromAxisAngle(Vec3::UNIT_Y, pi / 2));
	expectOverlap(b, Sphere(Vec3(0, 0, 2.9f), 1.0f), true, "near the long end");
	expectOverlap(b, Sphere(Vec3(0, 0, 3.1f), 1.0f), false, "past the long end");
	expectOverlap(b, Sphere(Vec3(1.4f, 0, 0), 1.0f), true, "near the short side");
	expectOverlap(b, Sphere(Vec3(1.6f, 0, 0), 1.0f), false, "past the short side");
	expectOverlap(b, Sphere(Vec3(0, 0, 0), 0.1f), true, "inside");
}

TEST(GeometryOverlap, OBBAABB)
{
	const AABB box(Vec3(-1, -1, -1), Vec3(1, 1, 1));
	const Quat turned = Quat::fromAxisAngle(Vec3::UNIT_Z, pi / 4);
	expectOverlap(OBB(Vec3(2.35f, 0, 0), Vec3(1, 1, 1), turned), box, true, "corner inside");
	expectOverlap(OBB(Vec3(2.5f, 0, 0), Vec3(1, 1, 1), turned), box, false, "corner away");
	expectOverlap(OBB(Vec3(0, 0, 0), Vec3(5, 0.1f, 0.1f), turned), box, true, "a long thin bar through it");
}

// =============================================================================================
// Capsule - Capsule, Capsule - Sphere
// =============================================================================================

TEST(GeometryOverlap, CapsuleCapsule)
{
	const Capsule a(Vec3(0, 0, 0), Vec3(0, 4, 0), 0.5f);
	expectOverlap(a, Capsule(Vec3(0.9f, 0, 0), Vec3(0.9f, 4, 0), 0.5f), true, "parallel, overlapping");
	expectOverlap(a, Capsule(Vec3(1, 0, 0), Vec3(1, 4, 0), 0.5f), true, "parallel, touching");
	expectOverlap(a, Capsule(Vec3(1.1f, 0, 0), Vec3(1.1f, 4, 0), 0.5f), false, "parallel, apart");
	expectOverlap(a, Capsule(Vec3(-2, 2, 0.9f), Vec3(2, 2, 0.9f), 0.5f), true, "crossing, overlapping");
	expectOverlap(a, Capsule(Vec3(-2, 2, 1.1f), Vec3(2, 2, 1.1f), 0.5f), false, "crossing, apart");
	expectOverlap(a, Capsule(Vec3(0, 4.9f, 0), Vec3(0, 8, 0), 0.5f), true, "end to end");
	expectOverlap(a, Capsule(Vec3(0, 5.1f, 0), Vec3(0, 8, 0), 0.5f), false, "end to end, apart");
}

TEST(GeometryOverlap, CapsuleSphere)
{
	const Capsule c(Vec3(0, 0, 0), Vec3(0, 4, 0), 0.5f);
	expectOverlap(c, Sphere(Vec3(1.4f, 2, 0), 1.0f), true, "beside");
	expectOverlap(c, Sphere(Vec3(1.6f, 2, 0), 1.0f), false, "beside, apart");
	expectOverlap(c, Sphere(Vec3(0, 5.4f, 0), 1.0f), true, "above the cap");
	expectOverlap(c, Sphere(Vec3(0, 5.6f, 0), 1.0f), false, "above the cap, apart");
	// Diagonally above the end: within 1.5 of the axis line, but 1.56 from the end point.
	expectOverlap(c, Sphere(Vec3(1.1f, 5.1f, 0), 1.0f), false, "diagonal, apart");
}

// =============================================================================================
// Triangle - AABB (separating axis theorem, 13 axes), Triangle - Sphere
// =============================================================================================

TEST(GeometryOverlap, TriangleAABB)
{
	const AABB box(Vec3(-1, -1, -1), Vec3(1, 1, 1));
	expectOverlap(Triangle(Vec3(-0.5f, 0, 0), Vec3(0, 0.5f, 0), Vec3(0.5f, 0, 0)), box, true, "inside");
	expectOverlap(Triangle(Vec3(-10, -10, 0), Vec3(0, 10, 0), Vec3(10, -10, 0)), box, true,
		"large triangle cutting through, no vertex inside");
	expectOverlap(Triangle(Vec3(2, 0, 0), Vec3(3, 1, 0), Vec3(3, -1, 0)), box, false, "beside");
	expectOverlap(Triangle(Vec3(1, 0, 0), Vec3(3, 1, 0), Vec3(3, -1, 0)), box, true, "a vertex touching a face");
	expectOverlap(Triangle(Vec3(-10, -10, 1.1f), Vec3(0, 10, 1.1f), Vec3(10, -10, 1.1f)), box, false, "plane above the box");
}

TEST(GeometryOverlap, TriangleAABBSeparatedByTheTrianglePlane)
{
	// A triangle tilted near a corner: every vertex is outside the box's slabs on some axis,
	// but only the triangle's normal tells whether it reaches the corner (1, 1, 1).
	// Its plane is x + y + z = k: the corner is on it when k = 3.
	auto tilted = [](float k) { return Triangle(Vec3(k, 0, 0), Vec3(0, k, 0), Vec3(0, 0, k)); };
	const AABB box(Vec3(-1, -1, -1), Vec3(1, 1, 1));
	expectOverlap(tilted(2.9f), box, true, "k = 2.9");
	expectOverlap(tilted(3.1f), box, false, "k = 3.1");
}

TEST(GeometryOverlap, TriangleAABBMatchesSampling)
{
	const AABB box(Vec3(-1, -1, -1), Vec3(1, 1, 1));
	int decided = 0;
	for (int i = 0; i < 60; ++i)
	{
		auto vertex = [&](int k) {
			return Vec3(wave(i * 3 + k, 1.3f, 0.2f) * 3.0f, wave(i * 3 + k, 2.7f, 1.1f) * 3.0f, wave(i * 3 + k, 0.8f, 2.3f) * 3.0f);
		};
		const Triangle t(vertex(0), vertex(1), vertex(2));
		const SampledOverlap s = sample(samplesOf(t), box);
		if (s.sampleInside)
			expectOverlap(t, box, true, "triangle " + std::to_string(i));
		else if (s.closestDistance > 0.15f)
			expectOverlap(t, box, false, "triangle " + std::to_string(i));
		else
			continue;
		++decided;
	}
	EXPECT_GE(decided, 40);
}

TEST(GeometryOverlap, TriangleSphere)
{
	const Triangle t(Vec3(0, 0, 0), Vec3(0, 4, 0), Vec3(4, 0, 0));
	expectOverlap(t, Sphere(Vec3(1, 1, 0.9f), 1.0f), true, "above the face");
	expectOverlap(t, Sphere(Vec3(1, 1, 1.1f), 1.0f), false, "above the face, apart");
	expectOverlap(t, Sphere(Vec3(-0.9f, 2, 0), 1.0f), true, "beside an edge");
	expectOverlap(t, Sphere(Vec3(-1.1f, 2, 0), 1.0f), false, "beside an edge, apart");
	expectOverlap(t, Sphere(Vec3(-0.6f, -0.6f, 0), 1.0f), true, "near a vertex (0.85)");
	expectOverlap(t, Sphere(Vec3(-0.75f, -0.75f, 0), 1.0f), false, "near a vertex (1.06)");
	expectOverlap(t, Sphere(Vec3(1, 1, 0), 0.1f), true, "on the triangle");
}

// =============================================================================================
// classify against a plane
// =============================================================================================

TEST(GeometryClassify, Sphere)
{
	const Plane ground(Vec3(0, 1, 0), 0.0f);
	EXPECT_EQ(classify(ground, Sphere(Vec3(0, 2, 0), 1.0f)), Side::Front);
	EXPECT_EQ(classify(ground, Sphere(Vec3(0, -2, 0), 1.0f)), Side::Back);
	EXPECT_EQ(classify(ground, Sphere(Vec3(0, 0.5f, 0), 1.0f)), Side::Intersecting);
	EXPECT_EQ(classify(ground, Sphere(Vec3(0, 1, 0), 1.0f)), Side::Intersecting);	// touching counts
	EXPECT_EQ(classify(ground, Sphere(Vec3(0, -1, 0), 1.0f)), Side::Intersecting);
}

TEST(GeometryClassify, AABB)
{
	const Plane ground(Vec3(0, 1, 0), 0.0f);
	EXPECT_EQ(classify(ground, AABB(Vec3(0, 0.5f, 0), Vec3(1, 1.5f, 1))), Side::Front);
	EXPECT_EQ(classify(ground, AABB(Vec3(0, -1.5f, 0), Vec3(1, -0.5f, 1))), Side::Back);
	EXPECT_EQ(classify(ground, AABB(Vec3(0, -0.5f, 0), Vec3(1, 0.5f, 1))), Side::Intersecting);
	EXPECT_EQ(classify(ground, AABB(Vec3(0, 0, 0), Vec3(1, 1, 1))), Side::Intersecting);	// touching

	// Oblique plane x + y = 2.9 (normalised): the corner (1.5, 1.5, z) reaches 3.
	const Plane oblique = Plane::fromPointNormal(Vec3(1.45f, 1.45f, 0), Vec3(1, 1, 0).normalisedCopy());
	EXPECT_EQ(classify(oblique, AABB(Vec3(0, 0, 0), Vec3(1.5f, 1.5f, 1))), Side::Intersecting);
	EXPECT_EQ(classify(oblique, AABB(Vec3(0, 0, 0), Vec3(1.4f, 1.4f, 1))), Side::Back);
}

TEST(GeometryClassify, OBB)
{
	// A unit cube turned by 45 degrees about Z reaches sqrt(2) = 1.414 below its center.
	const Plane ground(Vec3(0, 1, 0), 0.0f);
	const Quat turned = Quat::fromAxisAngle(Vec3::UNIT_Z, pi / 4);
	EXPECT_EQ(classify(ground, OBB(Vec3(0, 1.5f, 0), Vec3(1, 1, 1), turned)), Side::Front);
	EXPECT_EQ(classify(ground, OBB(Vec3(0, 1.3f, 0), Vec3(1, 1, 1), turned)), Side::Intersecting);
	EXPECT_EQ(classify(ground, OBB(Vec3(0, -1.5f, 0), Vec3(1, 1, 1), turned)), Side::Back);
}

TEST(GeometryClassify, Capsule)
{
	const Plane ground(Vec3(0, 1, 0), 0.0f);
	EXPECT_EQ(classify(ground, Capsule(Vec3(0, 1, 0), Vec3(0, 3, 0), 0.5f)), Side::Front);
	EXPECT_EQ(classify(ground, Capsule(Vec3(0, -1, 0), Vec3(0, 3, 0), 0.5f)), Side::Intersecting);
	EXPECT_EQ(classify(ground, Capsule(Vec3(0, 0.4f, 0), Vec3(5, 3, 0), 0.5f)), Side::Intersecting);
	EXPECT_EQ(classify(ground, Capsule(Vec3(-3, -1, 0), Vec3(3, -1, 0), 0.5f)), Side::Back);
}

TEST(GeometryClassify, FlippedPlaneSwapsFrontAndBack)
{
	const Plane ground(Vec3(0, 1, 0), 0.0f);
	const Sphere above(Vec3(0, 2, 0), 1.0f);
	EXPECT_EQ(classify(ground, above), Side::Front);
	EXPECT_EQ(classify(ground.flipped(), above), Side::Back);
}

// =============================================================================================
// Frustum culling
// =============================================================================================

TEST(GeometryFrustumCulling, Sphere)
{
	const Frustum f = square90();
	expectOverlap(f, Sphere(Vec3(0, 0, 5), 1.0f), true, "in front");
	expectOverlap(f, Sphere(Vec3(0, 0, -5), 1.0f), false, "behind the camera");
	expectOverlap(f, Sphere(Vec3(0, 0, 12), 1.0f), false, "beyond the far plane");
	expectOverlap(f, Sphere(Vec3(0, 0, 10.5f), 1.0f), true, "straddling the far plane");
	expectOverlap(f, Sphere(Vec3(0, 0, 0.5f), 1.0f), true, "straddling the near plane");
	// Right side at z = 5 is x = 5; (6, 0, 5) is 0.707 from that plane.
	expectOverlap(f, Sphere(Vec3(6, 0, 5), 0.5f), false, "beside, too small to reach in");
	expectOverlap(f, Sphere(Vec3(6, 0, 5), 1.0f), true, "beside, large enough to reach in");
}

TEST(GeometryFrustumCulling, AABB)
{
	const Frustum f = square90();
	expectOverlap(f, AABB(Vec3(-1, -1, 4), Vec3(1, 1, 6)), true, "in front");
	expectOverlap(f, AABB(Vec3(-1, -1, -6), Vec3(1, 1, -4)), false, "behind the camera");
	expectOverlap(f, AABB(Vec3(20, -1, 4), Vec3(22, 1, 6)), false, "far to the right");
	expectOverlap(f, AABB(Vec3(-50, -50, -50), Vec3(50, 50, 50)), true, "the frustum inside the box");
	expectOverlap(f, AABB(Vec3(4.5f, -1, 4), Vec3(6, 1, 6)), true, "straddling the right side");
}

TEST(GeometryFrustumCulling, OBB)
{
	const Frustum f = square90();
	const Quat q = Quat::fromAxisAngle(Vec3(1, 2, 3).normalisedCopy(), 0.8f);
	expectOverlap(f, OBB(Vec3(0, 0, 5), Vec3(1, 1, 1), q), true, "in front");
	expectOverlap(f, OBB(Vec3(0, 0, -5), Vec3(1, 1, 1), q), false, "behind the camera");
	expectOverlap(f, OBB(Vec3(20, 0, 5), Vec3(1, 1, 1), q), false, "far to the right");
	// A long thin bar behind the camera, along X: entirely behind the near plane.
	expectOverlap(f, OBB(Vec3(0, 0, -1), Vec3(50, 0.1f, 0.1f), Quat::IDENTITY), false, "long bar behind");
}

TEST(GeometryFrustumCulling, NeverRejectsAVisibleObject)
{
	// The guarantee of a conservative test (ADR-0010, section 5): if any point of the object is
	// inside the frustum, the object is kept. Spheres and boxes all over the place.
	const Frustum f = square90();
	for (int i = 0; i < 200; ++i)
	{
		const Vec3 c(wave(i, 1.3f, 0.1f) * 12.0f, wave(i, 2.1f, 0.7f) * 12.0f, wave(i, 0.9f, 1.9f) * 12.0f);
		const float r = 0.3f + 2.0f * std::abs(wave(i, 1.7f, 0.3f));
		const OBB box(c, Vec3(r, r * 0.5f, r * 1.5f), Quat::fromAxisAngle(Vec3(1, 2, 3).normalisedCopy(), wave(i, 0.7f, 0.4f) * pi));

		bool visible = false;
		for (const Vec3& p : samplesOf(box, 6))
			visible = visible || insideFrustum(f, p);
		if (visible)
		{
			EXPECT_TRUE(intersects(f, box)) << "OBB " << i;
			EXPECT_TRUE(intersects(f, box.toAABB())) << "AABB " << i;
			EXPECT_TRUE(intersects(f, Sphere(c, std::sqrt(r * r + r * r * 0.25f + r * r * 2.25f)))) << "sphere " << i;
		}
	}
}

TEST(GeometryFrustumCulling, RejectsWhatIsEntirelyBehindOnePlane)
{
	// The other half of the contract: entirely on the back side of any one plane is rejected.
	const Frustum f = square90();
	for (int i = 0; i < 200; ++i)
	{
		const Vec3 c(wave(i, 1.3f, 0.1f) * 12.0f, wave(i, 2.1f, 0.7f) * 12.0f, wave(i, 0.9f, 1.9f) * 12.0f);
		const Sphere s(c, 0.3f + 2.0f * std::abs(wave(i, 1.7f, 0.3f)));
		bool behindOne = false;
		for (std::size_t k = 0; k < 6; ++k)
			behindOne = behindOne || f.plane(k).signedDistance(s.center) < -s.radius;
		if (behindOne)
			EXPECT_FALSE(intersects(f, s)) << "sphere " << i;
	}
}
