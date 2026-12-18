#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "Geometry/AABB.h"
#include "Geometry/DynamicBVH.h"
#include "Geometry/Intersection.h"
#include "Geometry/OBB.h"
#include "Geometry/Sphere.h"
#include "GeometryTestHelpers.h"
#include "Math/Quaternion.h"

// ADR-0011, step 3: overlap queries.
//
//   template<typename Shape, typename F> void query(const Shape& shape, F&& callback) const;
//
// Shape is AABB, Sphere or OBB. The callback is called as callback(ProxyId) for every leaf
// whose FAT box intersects the shape (closed: touching counts), each leaf at most once, and
// returns true to continue or false to stop the query.

namespace {
	using lattice::geometry::AABB;
	using lattice::geometry::DynamicBVH;
	using lattice::geometry::OBB;
	using lattice::geometry::Sphere;
	using lattice::geometry::intersects;
	using lattice::geometry::test::Random;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using ProxyId = DynamicBVH::ProxyId;

	AABB randomBox(Random& random)
	{
		const Vec3 center(random.uniform(-50, 50), random.uniform(-50, 50), random.uniform(-50, 50));
		const Vec3 half(random.uniform(0, 3), random.uniform(0, 3), random.uniform(0, 3));
		return AABB(center - half, center + half);
	}

	AABB randomQueryBox(Random& random)
	{
		const Vec3 center(random.uniform(-55, 55), random.uniform(-55, 55), random.uniform(-55, 55));
		const Vec3 half(random.uniform(0, 15), random.uniform(0, 15), random.uniform(0, 15));
		return AABB(center - half, center + half);
	}

	Sphere randomQuerySphere(Random& random)
	{
		return Sphere(Vec3(random.uniform(-55, 55), random.uniform(-55, 55), random.uniform(-55, 55)), random.uniform(0, 15));
	}

	OBB randomQueryOBB(Random& random)
	{
		const Vec3 center(random.uniform(-55, 55), random.uniform(-55, 55), random.uniform(-55, 55));
		const Vec3 half(random.uniform(0.5f, 15), random.uniform(0.5f, 15), random.uniform(0.5f, 15));
		const Vec3 axis = Vec3(random.uniform(-1, 1), random.uniform(-1, 1), random.uniform(0.2f, 1)).normalisedCopy();
		return OBB(center, half, Quat::fromAxisAngle(axis, random.uniform(-3, 3)));
	}

	// Every reported id, failing if one is reported twice.
	template<typename Shape>
	std::set<ProxyId> collect(const DynamicBVH& tree, const Shape& shape)
	{
		std::set<ProxyId> found;
		tree.query(shape, [&](ProxyId id) {
			EXPECT_TRUE(found.insert(id).second) << "proxy " << id << " reported twice";
			return true;
		});
		return found;
	}

	// The reference: a linear scan of the fat boxes with the narrow phase of ADR-0010.
	template<typename Shape>
	std::set<ProxyId> bruteForce(const DynamicBVH& tree, const std::vector<ProxyId>& live, const Shape& shape)
	{
		std::set<ProxyId> found;
		for (const ProxyId id : live)
			if (intersects(shape, tree.fatAABB(id)))
				found.insert(id);
		return found;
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

	// 100 random queries of each shape, each compared with the brute force.
	void expectQueriesMatch(const Scene& scene, Random& random, const std::string& when)
	{
		int nonEmpty = 0;
		for (int i = 0; i < 100; ++i)
		{
			const AABB box = randomQueryBox(random);
			const std::set<ProxyId> expected = bruteForce(scene.tree, scene.live, box);
			ASSERT_EQ(collect(scene.tree, box), expected) << when << ", AABB query " << i;
			nonEmpty += expected.empty() ? 0 : 1;

			const Sphere sphere = randomQuerySphere(random);
			ASSERT_EQ(collect(scene.tree, sphere), bruteForce(scene.tree, scene.live, sphere)) << when << ", sphere query " << i;

			const OBB obb = randomQueryOBB(random);
			ASSERT_EQ(collect(scene.tree, obb), bruteForce(scene.tree, scene.live, obb)) << when << ", OBB query " << i;
		}
		EXPECT_GT(nonEmpty, 30) << when;	// the queries must find something to prove anything
	}
}

// =============================================================================================
// Simple cases
// =============================================================================================

TEST(DynamicBVHQuery, EmptyTreeReportsNothing)
{
	const DynamicBVH tree;
	EXPECT_TRUE(collect(tree, AABB(Vec3(-100), Vec3(100))).empty());
	EXPECT_TRUE(collect(tree, Sphere(Vec3(0), 100.0f)).empty());
	EXPECT_TRUE(collect(tree, OBB(Vec3(0), Vec3(100), Quat::IDENTITY)).empty());
}

TEST(DynamicBVHQuery, SingleProxy)
{
	DynamicBVH tree;
	const ProxyId id = tree.insert(AABB(Vec3(0), Vec3(1)), 5);
	EXPECT_EQ(collect(tree, AABB(Vec3(0.5f), Vec3(3))), std::set<ProxyId>{ id });
	EXPECT_TRUE(collect(tree, AABB(Vec3(3), Vec3(4))).empty());
	EXPECT_EQ(collect(tree, Sphere(Vec3(0.5f), 0.1f)), std::set<ProxyId>{ id });
	EXPECT_TRUE(collect(tree, Sphere(Vec3(5), 1.0f)).empty());
}

TEST(DynamicBVHQuery, TouchingCounts)
{
	// Closed boxes (ADR-0010): a query that only touches a fat box reports it.
	DynamicBVH tree(0.0f);
	const ProxyId id = tree.insert(AABB(Vec3(0), Vec3(1)), 0);
	tree.insert(AABB(Vec3(10), Vec3(11)), 1);
	EXPECT_EQ(collect(tree, AABB(Vec3(1, 0, 0), Vec3(2, 1, 1))), std::set<ProxyId>{ id });
	EXPECT_EQ(collect(tree, Sphere(Vec3(2, 0.5f, 0.5f), 1.0f)), std::set<ProxyId>{ id });
}

TEST(DynamicBVHQuery, ConservativeByTheMargin)
{
	// ADR-0011, section 4: the fat box is tested, not the exact box. Exact box [0,1], margin 0.5:
	// a query at x = 1.3 misses the object but hits its fat box, and the object is reported.
	DynamicBVH tree(0.5f);
	const ProxyId id = tree.insert(AABB(Vec3(0), Vec3(1)), 0);
	EXPECT_EQ(collect(tree, AABB(Vec3(1.3f, 0, 0), Vec3(2, 1, 1))), std::set<ProxyId>{ id });
	EXPECT_TRUE(collect(tree, AABB(Vec3(1.6f, 0, 0), Vec3(2, 1, 1))).empty());
}

TEST(DynamicBVHQuery, LargeQueryReportsEverything)
{
	Scene scene;
	Random random(21);
	fill(scene, random, 300);
	const std::set<ProxyId> all(scene.live.begin(), scene.live.end());
	EXPECT_EQ(collect(scene.tree, AABB(Vec3(-1000), Vec3(1000))), all);
	EXPECT_EQ(collect(scene.tree, Sphere(Vec3(0), 1000.0f)), all);
	EXPECT_EQ(collect(scene.tree, OBB(Vec3(0), Vec3(1000), Quat::fromAxisAngle(Vec3::UNIT_Y, 0.5f))), all);
}

TEST(DynamicBVHQuery, QueryFarAwayReportsNothing)
{
	Scene scene;
	Random random(22);
	fill(scene, random, 300);
	EXPECT_TRUE(collect(scene.tree, AABB(Vec3(500), Vec3(600))).empty());
	EXPECT_TRUE(collect(scene.tree, Sphere(Vec3(-500, 0, 0), 10.0f)).empty());
}

TEST(DynamicBVHQuery, OBBTurnedBetweenTwoBoxes)
{
	// Two boxes at opposite corners of a square: a thin bar along the other diagonal passes
	// between them. Its AABB covers both, so a test with the AABB of the OBB would be wrong.
	DynamicBVH tree(0.0f);
	tree.insert(AABB(Vec3(4, -5, -1), Vec3(5, -4, 1)), 0);
	tree.insert(AABB(Vec3(-5, 4, -1), Vec3(-4, 5, 1)), 1);
	const OBB bar(Vec3(0), Vec3(7, 0.2f, 0.2f), Quat::fromAxisAngle(Vec3::UNIT_Z, 3.14159265f / 4));	// along (1, 1)
	EXPECT_TRUE(collect(tree, bar).empty());
}

// =============================================================================================
// The callback
// =============================================================================================

TEST(DynamicBVHQuery, ReturningFalseStops)
{
	Scene scene;
	Random random(23);
	fill(scene, random, 300);
	int calls = 0;
	scene.tree.query(AABB(Vec3(-1000), Vec3(1000)), [&](ProxyId) {
		++calls;
		return false;
	});
	EXPECT_EQ(calls, 1);
}

TEST(DynamicBVHQuery, StopsAfterTheNthResult)
{
	Scene scene;
	Random random(24);
	fill(scene, random, 300);
	int calls = 0;
	scene.tree.query(Sphere(Vec3(0), 1000.0f), [&](ProxyId) { return ++calls < 10; });
	EXPECT_EQ(calls, 10);
}

TEST(DynamicBVHQuery, CallbackCanReadTheTree)
{
	// The usual pattern: from the id, get back to the object with userData.
	DynamicBVH tree;
	tree.insert(AABB(Vec3(0), Vec3(1)), 100);
	tree.insert(AABB(Vec3(2), Vec3(3)), 200);
	tree.insert(AABB(Vec3(50), Vec3(51)), 300);
	std::set<std::uint64_t> data;
	tree.query(AABB(Vec3(-1), Vec3(4)), [&](ProxyId id) {
		data.insert(tree.userData(id));
		return true;
	});
	EXPECT_EQ(data, (std::set<std::uint64_t>{ 100, 200 }));
}

TEST(DynamicBVHQuery, AcceptsANamedCallable)
{
	// An lvalue function object, not only a temporary lambda.
	DynamicBVH tree;
	const ProxyId id = tree.insert(AABB(Vec3(0), Vec3(1)), 0);
	std::vector<ProxyId> found;
	auto callback = [&found](ProxyId p) {
		found.push_back(p);
		return true;
	};
	tree.query(AABB(Vec3(0), Vec3(1)), callback);
	tree.query(Sphere(Vec3(0.5f), 1.0f), callback);
	EXPECT_EQ(found, (std::vector<ProxyId>{ id, id }));
}

// =============================================================================================
// Against brute force
// =============================================================================================

TEST(DynamicBVHQuery, MatchesBruteForce)
{
	Scene scene;
	Random random(25);
	fill(scene, random, 500);
	expectQueriesMatch(scene, random, "500 boxes");
}

TEST(DynamicBVHQuery, MatchesBruteForceAfterRemoves)
{
	Scene scene;
	Random random(26);
	fill(scene, random, 500);
	// Remove every third proxy.
	std::vector<ProxyId> kept;
	for (std::size_t i = 0; i < scene.live.size(); ++i)
	{
		if (i % 3 == 0)
			scene.tree.remove(scene.live[i]);
		else
			kept.push_back(scene.live[i]);
	}
	scene.live = kept;
	expectQueriesMatch(scene, random, "after removes");
}

TEST(DynamicBVHQuery, MatchesBruteForceAfterMoves)
{
	Scene scene;
	Random random(27);
	fill(scene, random, 500);
	for (int step = 0; step < 2000; ++step)
	{
		const ProxyId id = scene.live[random.next() % scene.live.size()];
		scene.tree.move(id, randomBox(random));
	}
	ASSERT_TRUE(scene.tree.validate());
	expectQueriesMatch(scene, random, "after moves");
}

TEST(DynamicBVHQuery, MatchesBruteForceInADenseCluster)
{
	// Everything overlaps everything: deep subtrees where no node can be skipped.
	Scene scene;
	Random random(28);
	for (int i = 0; i < 300; ++i)
	{
		const Vec3 c(random.uniform(-2, 2), random.uniform(-2, 2), random.uniform(-2, 2));
		scene.live.push_back(scene.tree.insert(AABB(c - Vec3(1), c + Vec3(1)), static_cast<std::uint64_t>(i)));
	}
	for (int i = 0; i < 50; ++i)
	{
		const Vec3 c(random.uniform(-4, 4), random.uniform(-4, 4), random.uniform(-4, 4));
		const AABB box(c - Vec3(0.5f), c + Vec3(0.5f));
		ASSERT_EQ(collect(scene.tree, box), bruteForce(scene.tree, scene.live, box)) << "query " << i;
	}
}
