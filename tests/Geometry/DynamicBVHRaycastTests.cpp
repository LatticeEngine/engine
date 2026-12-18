#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "Geometry/AABB.h"
#include "Geometry/DynamicBVH.h"
#include "Geometry/Intersection.h"
#include "Geometry/Ray.h"
#include "GeometryTestHelpers.h"

// ADR-0011, step 4: raycast.
//
//   template<typename F> void raycast(const Ray& ray, float maxT, F&& callback) const;
//
// callback(ProxyId, const Ray&, float maxT) is called for every leaf whose FAT box the ray
// hits with 0 <= t <= maxT, maxT being the current value. It returns the new maxT:
//   - the t of an exact hit, to keep only closer objects (closest hit);
//   - maxT unchanged, to see every object along the ray;
//   - 0, to stop at once.
// The nearer child is visited first, so that maxT shrinks early.

namespace {
	using lattice::geometry::AABB;
	using lattice::geometry::DynamicBVH;
	using lattice::geometry::Ray;
	using lattice::geometry::raycast;
	using lattice::geometry::test::Random;
	using lattice::math::Vec3;
	using ProxyId = DynamicBVH::ProxyId;

	AABB randomBox(Random& random)
	{
		const Vec3 center(random.uniform(-50, 50), random.uniform(-50, 50), random.uniform(-50, 50));
		const Vec3 half(random.uniform(0.2f, 3), random.uniform(0.2f, 3), random.uniform(0.2f, 3));
		return AABB(center - half, center + half);
	}

	Ray randomRay(Random& random)
	{
		const Vec3 origin(random.uniform(-70, 70), random.uniform(-70, 70), random.uniform(-70, 70));
		const Vec3 target(random.uniform(-40, 40), random.uniform(-40, 40), random.uniform(-40, 40));
		return Ray(origin, (target - origin).normalisedCopy());
	}

	// A scene that also remembers the exact boxes, for the exact tests run by the callbacks.
	struct Scene {
		DynamicBVH tree;
		std::map<ProxyId, AABB> exact;
	};

	void fill(Scene& scene, Random& random, int count)
	{
		for (int i = 0; i < count; ++i)
		{
			const AABB box = randomBox(random);
			scene.exact[scene.tree.insert(box, static_cast<std::uint64_t>(i))] = box;
		}
	}

	// Every leaf reported when the callback never shrinks maxT, failing on duplicates.
	std::set<ProxyId> allHits(const DynamicBVH& tree, const Ray& ray, float maxT)
	{
		std::set<ProxyId> found;
		tree.raycast(ray, maxT, [&](ProxyId id, const Ray&, float currentMaxT) {
			EXPECT_TRUE(found.insert(id).second) << "proxy " << id << " reported twice";
			return currentMaxT;
		});
		return found;
	}

	// Reference: every fat box the ray hits within maxT.
	std::set<ProxyId> bruteForceHits(const Scene& scene, const Ray& ray, float maxT)
	{
		std::set<ProxyId> found;
		for (const auto& [id, box] : scene.exact)
		{
			const std::optional<float> t = raycast(ray, scene.tree.fatAABB(id));
			if (t && *t <= maxT)
				found.insert(id);
		}
		return found;
	}

	struct ClosestHit {
		ProxyId id = DynamicBVH::NULL_PROXY;
		float t = 0.0f;
		int calls = 0;
	};

	// The usual closest-hit pattern: exact test in the callback, return its t to clip.
	ClosestHit closestHit(const Scene& scene, const Ray& ray, float maxT)
	{
		ClosestHit best;
		scene.tree.raycast(ray, maxT, [&](ProxyId id, const Ray& r, float currentMaxT) {
			++best.calls;
			const std::optional<float> t = raycast(r, scene.exact.at(id));
			if (!t || *t > currentMaxT)
				return currentMaxT;	// missed the exact box, or farther: keep going
			best.id = id;
			best.t = *t;
			return *t;
		});
		return best;
	}

	ClosestHit bruteForceClosest(const Scene& scene, const Ray& ray, float maxT)
	{
		ClosestHit best;
		best.t = maxT;
		for (const auto& [id, box] : scene.exact)
		{
			const std::optional<float> t = raycast(ray, box);
			if (t && *t <= best.t)
			{
				best.id = id;
				best.t = *t;
			}
		}
		return best;
	}

	// A row of unit cubes along X, 3 apart, starting at x = 0.
	Scene row(int count, float margin = 0.1f)
	{
		Scene scene{ DynamicBVH(margin), {} };
		for (int i = 0; i < count; ++i)
		{
			const AABB box(Vec3(3.0f * static_cast<float>(i), 0, 0), Vec3(3.0f * static_cast<float>(i) + 1, 1, 1));
			scene.exact[scene.tree.insert(box, static_cast<std::uint64_t>(i))] = box;
		}
		return scene;
	}

	const Ray alongX(Vec3(-10, 0.5f, 0.5f), Vec3(1, 0, 0));
}

// =============================================================================================
// Simple cases
// =============================================================================================

TEST(DynamicBVHRaycast, EmptyTree)
{
	const DynamicBVH tree;
	EXPECT_TRUE(allHits(tree, alongX, 1000.0f).empty());
}

TEST(DynamicBVHRaycast, HitsAlongARow)
{
	const Scene scene = row(10);
	EXPECT_EQ(allHits(scene.tree, alongX, 1000.0f).size(), 10u);
}

TEST(DynamicBVHRaycast, MaxTLimitsTheRay)
{
	// Fat boxes start at x = 3i - 0.1, at t = 9.9 + 3i from x = -10.
	const Scene scene = row(10);
	EXPECT_EQ(allHits(scene.tree, alongX, 9.0f).size(), 0u);
	EXPECT_EQ(allHits(scene.tree, alongX, 10.0f).size(), 1u);
	EXPECT_EQ(allHits(scene.tree, alongX, 16.0f).size(), 3u);	// 9.9, 12.9, 15.9
}

TEST(DynamicBVHRaycast, MaxTIsInclusive)
{
	// margin 0: the first box is hit at exactly t = 10.
	const Scene scene = row(3, 0.0f);
	EXPECT_EQ(allHits(scene.tree, alongX, 10.0f).size(), 1u);
}

TEST(DynamicBVHRaycast, NothingBehindTheRay)
{
	const Scene scene = row(10);
	EXPECT_TRUE(allHits(scene.tree, Ray(Vec3(-10, 0.5f, 0.5f), Vec3(-1, 0, 0)), 1000.0f).empty());
	// From the middle of the row, looking back: only the boxes on the left.
	EXPECT_EQ(allHits(scene.tree, Ray(Vec3(14, 0.5f, 0.5f), Vec3(-1, 0, 0)), 1000.0f).size(), 5u);
}

TEST(DynamicBVHRaycast, MissingTheRow)
{
	const Scene scene = row(10);
	EXPECT_TRUE(allHits(scene.tree, Ray(Vec3(-10, 3, 0.5f), Vec3(1, 0, 0)), 1000.0f).empty());
	EXPECT_TRUE(allHits(scene.tree, Ray(Vec3(1.5f, -10, 0.5f), Vec3(0, 1, 0)), 1000.0f).empty());	// in a gap
}

TEST(DynamicBVHRaycast, StartingInsideABox)
{
	// A ray that starts inside a fat box hits it at t = 0 (ADR-0010): reported even with maxT = 0.
	const Scene scene = row(10);
	const Ray inside(Vec3(0.5f, 0.5f, 0.5f), Vec3(1, 0, 0));
	EXPECT_EQ(allHits(scene.tree, inside, 0.0f).size(), 1u);
	EXPECT_EQ(allHits(scene.tree, inside, 1000.0f).size(), 10u);
}

// =============================================================================================
// The callback and maxT
// =============================================================================================

TEST(DynamicBVHRaycast, ReturningZeroStops)
{
	const Scene scene = row(50);
	int calls = 0;
	scene.tree.raycast(alongX, 1000.0f, [&](ProxyId, const Ray&, float) {
		++calls;
		return 0.0f;
	});
	EXPECT_EQ(calls, 1);
}

TEST(DynamicBVHRaycast, CallbackReceivesTheRayAndTheCurrentMaxT)
{
	// Each call sees the value returned by the previous one.
	const Scene scene = row(50);
	float lastReturned = 500.0f;
	int calls = 0;
	scene.tree.raycast(alongX, 500.0f, [&](ProxyId, const Ray& r, float maxT) {
		++calls;
		EXPECT_EQ(r.origin, alongX.origin);
		EXPECT_EQ(r.direction, alongX.direction);
		EXPECT_FLOAT_EQ(maxT, lastReturned);
		lastReturned = maxT - 1.0f;	// shrink a little every time
		return lastReturned;
	});
	EXPECT_GT(calls, 1);
}

TEST(DynamicBVHRaycast, ClosestHitAlongARow)
{
	const Scene scene = row(100);
	const ClosestHit hit = closestHit(scene, alongX, 1000.0f);
	EXPECT_EQ(scene.tree.userData(hit.id), 0u);	// the first cube of the row
	EXPECT_FLOAT_EQ(hit.t, 10.0f);
}

TEST(DynamicBVHRaycast, ClippingSkipsWhatIsFarther)
{
	// The whole point of returning t: once the first cube is found, the 99 others are skipped.
	// Nearer child first makes the first cube the first leaf reached.
	const Scene scene = row(100);
	EXPECT_LE(closestHit(scene, alongX, 1000.0f).calls, 3);

	// Same from the other end.
	const Ray back(Vec3(400, 0.5f, 0.5f), Vec3(-1, 0, 0));
	const ClosestHit hit = closestHit(scene, back, 1000.0f);
	EXPECT_EQ(scene.tree.userData(hit.id), 99u);
	EXPECT_LE(hit.calls, 3);
}

TEST(DynamicBVHRaycast, ExactMissInsideAFatBox)
{
	// Margin 1: the ray passes 0.5 above the cube, through its fat box but not the cube.
	// The callback is called, the exact test misses, and the next cube is the closest hit.
	Scene scene{ DynamicBVH(1.0f), {} };
	const AABB low(Vec3(0, -0.5f, 0), Vec3(1, 0.5f, 1));
	const AABB high(Vec3(5, 0, 0), Vec3(6, 2, 1));
	scene.exact[scene.tree.insert(low, 0)] = low;
	const ProxyId highId = scene.tree.insert(high, 1);
	scene.exact[highId] = high;

	const Ray ray(Vec3(-10, 1, 0.5f), Vec3(1, 0, 0));
	const ClosestHit hit = closestHit(scene, ray, 1000.0f);
	EXPECT_EQ(hit.id, highId);
	EXPECT_FLOAT_EQ(hit.t, 15.0f);
	EXPECT_EQ(hit.calls, 2);
}

TEST(DynamicBVHRaycast, AcceptsANamedCallable)
{
	const Scene scene = row(3);
	int calls = 0;
	auto callback = [&calls](ProxyId, const Ray&, float maxT) {
		++calls;
		return maxT;
	};
	scene.tree.raycast(alongX, 1000.0f, callback);
	EXPECT_EQ(calls, 3);
}

// =============================================================================================
// Against brute force
// =============================================================================================

TEST(DynamicBVHRaycast, AllHitsMatchBruteForce)
{
	Scene scene;
	Random random(31);
	fill(scene, random, 500);
	int nonEmpty = 0;
	for (int i = 0; i < 200; ++i)
	{
		const Ray ray = randomRay(random);
		const float maxT = i % 2 == 0 ? 1000.0f : random.uniform(10, 100);
		const std::set<ProxyId> expected = bruteForceHits(scene, ray, maxT);
		ASSERT_EQ(allHits(scene.tree, ray, maxT), expected) << "ray " << i;
		nonEmpty += expected.empty() ? 0 : 1;
	}
	EXPECT_GT(nonEmpty, 50);
}

TEST(DynamicBVHRaycast, ClosestHitMatchesBruteForce)
{
	Scene scene;
	Random random(32);
	fill(scene, random, 500);
	int hits = 0;
	for (int i = 0; i < 200; ++i)
	{
		const Ray ray = randomRay(random);
		const ClosestHit expected = bruteForceClosest(scene, ray, 1000.0f);
		const ClosestHit actual = closestHit(scene, ray, 1000.0f);
		ASSERT_EQ(actual.id == DynamicBVH::NULL_PROXY, expected.id == DynamicBVH::NULL_PROXY) << "ray " << i;
		if (expected.id == DynamicBVH::NULL_PROXY)
			continue;
		++hits;
		// Two boxes can be hit at the same t: compare t, not the id.
		EXPECT_FLOAT_EQ(actual.t, expected.t) << "ray " << i;
	}
	EXPECT_GT(hits, 50);
}

TEST(DynamicBVHRaycast, ClosestHitAfterMoves)
{
	Scene scene;
	Random random(33);
	fill(scene, random, 300);
	std::vector<ProxyId> ids;
	for (const auto& [id, box] : scene.exact)
		ids.push_back(id);
	for (int step = 0; step < 1000; ++step)
	{
		const ProxyId id = ids[random.next() % ids.size()];
		const AABB box = randomBox(random);
		scene.tree.move(id, box);
		scene.exact[id] = box;
	}
	for (int i = 0; i < 100; ++i)
	{
		const Ray ray = randomRay(random);
		const ClosestHit expected = bruteForceClosest(scene, ray, 1000.0f);
		const ClosestHit actual = closestHit(scene, ray, 1000.0f);
		ASSERT_EQ(actual.id == DynamicBVH::NULL_PROXY, expected.id == DynamicBVH::NULL_PROXY) << "ray " << i;
		if (expected.id != DynamicBVH::NULL_PROXY)
			EXPECT_FLOAT_EQ(actual.t, expected.t) << "ray " << i;
	}
}

TEST(DynamicBVHRaycast, ClosestHitVisitsFewLeaves)
{
	// A 10 x 10 x 10 grid of cubes: a ray through it crosses many fat boxes, but clipping and
	// nearer-child-first keep the closest-hit callbacks far below that number.
	Scene scene;
	for (int i = 0; i < 10; ++i)
		for (int j = 0; j < 10; ++j)
			for (int k = 0; k < 10; ++k)
			{
				const Vec3 corner = Vec3(static_cast<float>(i), static_cast<float>(j), static_cast<float>(k)) * 3.0f;
				const AABB box(corner, corner + Vec3(2));
				scene.exact[scene.tree.insert(box, static_cast<std::uint64_t>(scene.exact.size()))] = box;
			}

	Random random(34);
	int calls = 0;
	int crossed = 0;
	for (int i = 0; i < 200; ++i)
	{
		const Vec3 origin(random.uniform(-40, 70), random.uniform(-40, 70), -30.0f);
		const Vec3 target(random.uniform(0, 29), random.uniform(0, 29), random.uniform(0, 29));
		const Ray ray(origin, (target - origin).normalisedCopy());
		calls += closestHit(scene, ray, 1000.0f).calls;
		crossed += static_cast<int>(bruteForceHits(scene, ray, 1000.0f).size());
	}
	EXPECT_LT(calls * 3, crossed);
}
