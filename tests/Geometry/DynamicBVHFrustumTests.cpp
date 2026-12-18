#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <set>
#include <string>
#include <vector>

#include "Geometry/AABB.h"
#include "Geometry/DynamicBVH.h"
#include "Geometry/Frustum.h"
#include "Geometry/Intersection.h"
#include "GeometryTestHelpers.h"
#include "Math/Matrix.h"

// ADR-0011, step 5: frustum culling.
//
//   tree.query(frustum, callback)   same contract as the other queries (step 3)
//
// The result must be exactly the brute-force answer, intersects(frustum, fatAABB) on every
// leaf: conservative, a leaf is rejected only when its fat box is entirely behind one plane.
//
// The plane mask of section 5 (a node entirely in front of a plane: its children skip that
// plane; entirely inside: its subtree is reported without tests) is an optimisation and does
// not change the result. These tests also pass with the generic query of step 3: they are the
// safety net for writing the optimised version.

namespace {
	using lattice::geometry::AABB;
	using lattice::geometry::DynamicBVH;
	using lattice::geometry::Frustum;
	using lattice::geometry::intersects;
	using lattice::geometry::test::Random;
	using lattice::math::Mat4;
	using lattice::math::Vec3;
	using ProxyId = DynamicBVH::ProxyId;

	constexpr float pi = std::numbers::pi_v<float>;

	// Camera at eye, looking at target: the frustum in world space.
	Frustum camera(const Vec3& eye, const Vec3& target, float fovY = pi / 3, float nearZ = 0.5f, float farZ = 80.0f)
	{
		const Mat4 view = Mat4::lookAt(eye, target, Vec3::UNIT_Y);
		return Frustum::fromMatrix(Mat4::perspective(fovY, 16.0f / 9.0f, nearZ, farZ) * view);
	}

	AABB randomBox(Random& random)
	{
		const Vec3 center(random.uniform(-100, 100), random.uniform(-100, 100), random.uniform(-100, 100));
		const Vec3 half(random.uniform(0.2f, 4), random.uniform(0.2f, 4), random.uniform(0.2f, 4));
		return AABB(center - half, center + half);
	}

	struct Scene {
		DynamicBVH tree;
		std::vector<ProxyId> live;
	};

	void fill(Scene& scene, Random& random, int count)
	{
		for (int i = 0; i < count; ++i)
			scene.live.push_back(scene.tree.insert(randomBox(random), static_cast<std::uint64_t>(i)));
	}

	std::set<ProxyId> collect(const DynamicBVH& tree, const Frustum& f)
	{
		std::set<ProxyId> found;
		tree.query(f, [&](ProxyId id) {
			EXPECT_TRUE(found.insert(id).second) << "proxy " << id << " reported twice";
			return true;
		});
		return found;
	}

	std::set<ProxyId> bruteForce(const Scene& scene, const Frustum& f)
	{
		std::set<ProxyId> found;
		for (const ProxyId id : scene.live)
			if (intersects(f, scene.tree.fatAABB(id)))
				found.insert(id);
		return found;
	}

	// All 8 corners on the back side of the same plane: the box can be rejected.
	bool entirelyBehindOnePlane(const Frustum& f, const AABB& box)
	{
		for (std::size_t i = 0; i < 6; ++i)
		{
			bool allBehind = true;
			for (const Vec3& corner : box.corners())
				allBehind = allBehind && f.plane(i).signedDistance(corner) < 0.0f;
			if (allBehind)
				return true;
		}
		return false;
	}

	bool cornerInside(const Frustum& f, const AABB& box)
	{
		for (const Vec3& corner : box.corners())
		{
			bool inside = true;
			for (std::size_t i = 0; i < 6; ++i)
				inside = inside && f.plane(i).signedDistance(corner) >= 0.0f;
			if (inside)
				return true;
		}
		return false;
	}
}

// =============================================================================================
// Simple cases
// =============================================================================================

TEST(DynamicBVHFrustum, EmptyTree)
{
	const DynamicBVH tree;
	EXPECT_TRUE(collect(tree, camera(Vec3(0), Vec3(0, 0, 1))).empty());
}

TEST(DynamicBVHFrustum, InFrontAndBehind)
{
	DynamicBVH tree;
	const ProxyId front = tree.insert(AABB(Vec3(-1, -1, 9), Vec3(1, 1, 11)), 0);
	tree.insert(AABB(Vec3(-1, -1, -11), Vec3(1, 1, -9)), 1);		// behind the camera
	tree.insert(AABB(Vec3(-1, -1, 99), Vec3(1, 1, 101)), 2);		// beyond the far plane
	tree.insert(AABB(Vec3(60, -1, 9), Vec3(62, 1, 11)), 3);		// far to the right
	EXPECT_EQ(collect(tree, camera(Vec3(0), Vec3(0, 0, 1))), std::set<ProxyId>{ front });
}

TEST(DynamicBVHFrustum, CameraLookingTheOtherWay)
{
	DynamicBVH tree;
	tree.insert(AABB(Vec3(-1, -1, 9), Vec3(1, 1, 11)), 0);
	const ProxyId back = tree.insert(AABB(Vec3(-1, -1, -11), Vec3(1, 1, -9)), 1);
	EXPECT_EQ(collect(tree, camera(Vec3(0), Vec3(0, 0, -1))), std::set<ProxyId>{ back });
}

TEST(DynamicBVHFrustum, EverythingVisible)
{
	// A wide frustum seeing the whole scene: every leaf is reported, each once. With the plane
	// mask, the root is entirely inside and nothing below it is tested.
	Scene scene;
	Random random(41);
	for (int i = 0; i < 300; ++i)
	{
		const Vec3 c(random.uniform(-10, 10), random.uniform(-10, 10), random.uniform(40, 60));
		scene.live.push_back(scene.tree.insert(AABB(c - Vec3(0.5f), c + Vec3(0.5f)), static_cast<std::uint64_t>(i)));
	}
	const std::set<ProxyId> all(scene.live.begin(), scene.live.end());
	EXPECT_EQ(collect(scene.tree, camera(Vec3(0), Vec3(0, 0, 1), pi / 2, 1.0f, 200.0f)), all);
}

TEST(DynamicBVHFrustum, NothingVisible)
{
	Scene scene;
	Random random(42);
	for (int i = 0; i < 300; ++i)
	{
		const Vec3 c(random.uniform(-10, 10), random.uniform(-10, 10), random.uniform(-60, -40));
		scene.live.push_back(scene.tree.insert(AABB(c - Vec3(0.5f), c + Vec3(0.5f)), static_cast<std::uint64_t>(i)));
	}
	EXPECT_TRUE(collect(scene.tree, camera(Vec3(0), Vec3(0, 0, 1))).empty());
}

TEST(DynamicBVHFrustum, ReturningFalseStops)
{
	Scene scene;
	Random random(43);
	fill(scene, random, 500);
	const Frustum f = camera(Vec3(0, 0, -120), Vec3(0));	// sees most of the scene
	ASSERT_GT(bruteForce(scene, f).size(), 5u);
	int calls = 0;
	scene.tree.query(f, [&](ProxyId) { return ++calls < 5; });
	EXPECT_EQ(calls, 5);
}

TEST(DynamicBVHFrustum, ReturningFalseStopsInsideAFullyVisibleSubtree)
{
	// The plane mask reports whole subtrees without tests: stopping must still work there.
	Scene scene;
	Random random(44);
	for (int i = 0; i < 300; ++i)
	{
		const Vec3 c(random.uniform(-10, 10), random.uniform(-10, 10), random.uniform(40, 60));
		scene.live.push_back(scene.tree.insert(AABB(c - Vec3(0.5f), c + Vec3(0.5f)), static_cast<std::uint64_t>(i)));
	}
	int calls = 0;
	scene.tree.query(camera(Vec3(0), Vec3(0, 0, 1), pi / 2, 1.0f, 200.0f), [&](ProxyId) { return ++calls < 7; });
	EXPECT_EQ(calls, 7);
}

// =============================================================================================
// The contract of a conservative test
// =============================================================================================

TEST(DynamicBVHFrustum, NeverMissesAVisibleLeafNorReportsOneBehindAPlane)
{
	Scene scene;
	Random random(45);
	fill(scene, random, 500);
	for (int i = 0; i < 30; ++i)
	{
		const Vec3 eye(random.uniform(-120, 120), random.uniform(-40, 40), random.uniform(-120, 120));
		const Vec3 target(random.uniform(-30, 30), random.uniform(-30, 30), random.uniform(-30, 30));
		const Frustum f = camera(eye, target);
		const std::set<ProxyId> found = collect(scene.tree, f);
		for (const ProxyId id : scene.live)
		{
			const AABB& fat = scene.tree.fatAABB(id);
			if (cornerInside(f, fat))
				EXPECT_TRUE(found.count(id)) << "camera " << i << ": visible proxy " << id << " missed";
			if (entirelyBehindOnePlane(f, fat))
				EXPECT_FALSE(found.count(id)) << "camera " << i << ": proxy " << id << " is behind a plane";
		}
	}
}

// =============================================================================================
// Against brute force
// =============================================================================================

TEST(DynamicBVHFrustum, MatchesBruteForce)
{
	Scene scene;
	Random random(46);
	fill(scene, random, 1000);
	int nonEmpty = 0;
	for (int i = 0; i < 100; ++i)
	{
		const Vec3 eye(random.uniform(-120, 120), random.uniform(-60, 60), random.uniform(-120, 120));
		const Vec3 target(random.uniform(-50, 50), random.uniform(-50, 50), random.uniform(-50, 50));
		const Frustum f = camera(eye, target, random.uniform(0.3f, 2.0f), 0.5f, random.uniform(20, 300));
		const std::set<ProxyId> expected = bruteForce(scene, f);
		ASSERT_EQ(collect(scene.tree, f), expected) << "camera " << i;
		nonEmpty += expected.empty() ? 0 : 1;
	}
	EXPECT_GT(nonEmpty, 50);
}

TEST(DynamicBVHFrustum, MatchesBruteForceWhileObjectsMove)
{
	// A camera turning around the scene while objects move, as in a game loop.
	Scene scene;
	Random random(47);
	fill(scene, random, 500);
	for (int frame = 0; frame < 60; ++frame)
	{
		for (int k = 0; k < 20; ++k)
			scene.tree.move(scene.live[random.next() % scene.live.size()], randomBox(random));

		const float angle = 2.0f * pi * static_cast<float>(frame) / 60.0f;
		const Frustum f = camera(Vec3(150.0f * std::cos(angle), 20, 150.0f * std::sin(angle)), Vec3(0), pi / 3, 0.5f, 300.0f);
		ASSERT_EQ(collect(scene.tree, f), bruteForce(scene, f)) << "frame " << frame;
	}
}

TEST(DynamicBVHFrustum, OrthographicFrustum)
{
	// A shadow-map style box frustum: the planes are parallel by pairs.
	Scene scene;
	Random random(48);
	fill(scene, random, 500);
	const Mat4 view = Mat4::lookAt(Vec3(0, 100, 0), Vec3(0), Vec3::UNIT_Z);
	const Frustum f = Frustum::fromMatrix(Mat4::orthographic(-30, 30, -20, 20, 1, 200) * view);
	const std::set<ProxyId> expected = bruteForce(scene, f);
	EXPECT_FALSE(expected.empty());
	EXPECT_EQ(collect(scene.tree, f), expected);
}
