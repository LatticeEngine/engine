#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "Geometry/AABB.h"
#include "Geometry/DynamicBVH.h"
#include "GeometryTestHelpers.h"

// ADR-0011, step 2: SAH sibling choice, AVL balancing, move with fat boxes, areaRatio.
//
//   bool move(ProxyId id, const AABB& newBox);
//       false and nothing changes while newBox stays inside the fat box;
//       otherwise the leaf is re-inserted with newBox grown by margin, and it returns true.
//       The id and the userData are kept.
//   float areaRatio() const;
//       sum of the surface areas of the internal nodes (root included) / area of the root;
//       0 when there is no internal node (empty tree, single leaf).
//
// Balance (section 10): height <= 2 log2(n), whatever the order of insertion.

namespace {
	using lattice::geometry::AABB;
	using lattice::geometry::DynamicBVH;
	using lattice::geometry::test::Random;
	using lattice::geometry::test::vecNear;
	using lattice::math::Vec3;
	using ProxyId = DynamicBVH::ProxyId;

	int maxHeight(int proxyCount)
	{
		return static_cast<int>(std::ceil(2.0 * std::log2(static_cast<double>(proxyCount))));
	}

	AABB unitBoxAt(const Vec3& corner)
	{
		return AABB(corner, corner + Vec3(1));
	}

	AABB randomBox(Random& random)
	{
		const Vec3 center(random.uniform(-50, 50), random.uniform(-50, 50), random.uniform(-50, 50));
		const Vec3 half(random.uniform(0, 3), random.uniform(0, 3), random.uniform(0, 3));
		return AABB(center - half, center + half);
	}

	AABB grown(const AABB& box, float margin)
	{
		return AABB(box.min - Vec3(margin), box.max + Vec3(margin));
	}

	::testing::AssertionResult boxNear(const AABB& actual, const AABB& expected)
	{
		if (vecNear(actual.min, expected.min, 1e-5f) && vecNear(actual.max, expected.max, 1e-5f))
			return ::testing::AssertionSuccess();
		return ::testing::AssertionFailure() << actual << " instead of " << expected;
	}

	// Inserts boxes in the given order and checks the height after every insert.
	void expectBalancedInserts(const std::vector<AABB>& boxes, const std::string& name)
	{
		DynamicBVH tree;
		for (std::size_t i = 0; i < boxes.size(); ++i)
		{
			tree.insert(boxes[i], i);
			ASSERT_TRUE(tree.validate()) << name << ", insert " << i;
			if (i >= 1)
				ASSERT_LE(tree.height(), maxHeight(static_cast<int>(i + 1))) << name << ", insert " << i;
		}
	}
}

// =============================================================================================
// Balance
// =============================================================================================

TEST(DynamicBVHBalance, SortedAlongX)
{
	// Without balancing, each new box is closest to the last one and the tree becomes a list.
	std::vector<AABB> boxes;
	for (int i = 0; i < 1000; ++i)
		boxes.push_back(unitBoxAt(Vec3(2.0f * static_cast<float>(i), 0, 0)));
	expectBalancedInserts(boxes, "sorted along X");
}

TEST(DynamicBVHBalance, SortedInReverse)
{
	std::vector<AABB> boxes;
	for (int i = 1000; i > 0; --i)
		boxes.push_back(unitBoxAt(Vec3(2.0f * static_cast<float>(i), 0, 0)));
	expectBalancedInserts(boxes, "reverse order");
}

TEST(DynamicBVHBalance, SortedAlongADiagonal)
{
	std::vector<AABB> boxes;
	for (int i = 0; i < 1000; ++i)
		boxes.push_back(unitBoxAt(Vec3(static_cast<float>(i) * 1.5f)));
	expectBalancedInserts(boxes, "diagonal");
}

TEST(DynamicBVHBalance, GridInScanOrder)
{
	std::vector<AABB> boxes;
	for (int z = 0; z < 10; ++z)
		for (int y = 0; y < 10; ++y)
			for (int x = 0; x < 10; ++x)
				boxes.push_back(unitBoxAt(Vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)) * 3.0f));
	expectBalancedInserts(boxes, "grid");
}

TEST(DynamicBVHBalance, RandomBoxes)
{
	Random random(11);
	std::vector<AABB> boxes;
	for (int i = 0; i < 1000; ++i)
		boxes.push_back(randomBox(random));
	expectBalancedInserts(boxes, "random");
}

TEST(DynamicBVHBalance, IdenticalBoxes)
{
	// Every sibling has the same cost: the balance must still come from the rotations.
	expectBalancedInserts(std::vector<AABB>(500, unitBoxAt(Vec3(0))), "identical");
}

TEST(DynamicBVHBalance, StaysBalancedWhenRemovingFromOneSide)
{
	// Removing every box on the left leaves the right subtree alone: the removals must rebalance.
	DynamicBVH tree;
	std::vector<ProxyId> ids;
	for (int i = 0; i < 1024; ++i)
		ids.push_back(tree.insert(unitBoxAt(Vec3(2.0f * static_cast<float>(i), 0, 0)), static_cast<std::uint64_t>(i)));
	for (int i = 0; i < 900; ++i)
	{
		tree.remove(ids[static_cast<std::size_t>(i)]);
		ASSERT_TRUE(tree.validate()) << "remove " << i;
		ASSERT_LE(tree.height(), maxHeight(1024 - i - 1) + 1) << "remove " << i;
	}
	EXPECT_LE(tree.height(), maxHeight(124));
}

TEST(DynamicBVHBalance, StaysBalancedWhenRemovingEveryOther)
{
	DynamicBVH tree;
	std::vector<ProxyId> ids;
	for (int i = 0; i < 1024; ++i)
		ids.push_back(tree.insert(unitBoxAt(Vec3(2.0f * static_cast<float>(i), 0, 0)), static_cast<std::uint64_t>(i)));
	for (std::size_t i = 0; i < ids.size(); i += 2)
		tree.remove(ids[i]);
	EXPECT_TRUE(tree.validate());
	EXPECT_LE(tree.height(), maxHeight(512));
}

TEST(DynamicBVHBounds, HoldsEveryObject)
{
	DynamicBVH tree;
	EXPECT_TRUE(tree.bounds().isEmpty());
	const ProxyId first = tree.insert(unitBoxAt(Vec3(0)), 0);
	const ProxyId second = tree.insert(unitBoxAt(Vec3(50, 0, 0)), 1);
	EXPECT_TRUE(tree.bounds().contains(tree.fatAABB(first)));
	EXPECT_TRUE(tree.bounds().contains(tree.fatAABB(second)));
	tree.remove(second);
	EXPECT_EQ(tree.bounds().min, tree.fatAABB(first).min);
	EXPECT_EQ(tree.bounds().max, tree.fatAABB(first).max);
	tree.remove(first);
	EXPECT_TRUE(tree.bounds().isEmpty());
}

// =============================================================================================
// areaRatio and the SAH sibling choice
// =============================================================================================

TEST(DynamicBVHAreaRatio, NoInternalNode)
{
	DynamicBVH tree;
	EXPECT_FLOAT_EQ(tree.areaRatio(), 0.0f);
	tree.insert(unitBoxAt(Vec3(0)), 0);
	EXPECT_FLOAT_EQ(tree.areaRatio(), 0.0f);
}

TEST(DynamicBVHAreaRatio, TwoLeavesIsOne)
{
	// The only internal node is the root.
	DynamicBVH tree;
	tree.insert(unitBoxAt(Vec3(0)), 0);
	tree.insert(unitBoxAt(Vec3(5, 0, 0)), 1);
	EXPECT_FLOAT_EQ(tree.areaRatio(), 1.0f);
}

TEST(DynamicBVHAreaRatio, SahPairsTheNewLeafWithTheRoot)
{
	// a = [0,1], b = [1,2], then c = [10,11] along X (unit cubes, margin 0).
	// A greedy descent pairs c with its nearest leaf b: internal nodes [0,11] and [1,11].
	// SAH sees it is cheaper to pair c with the root (a, b): internal nodes [0,11] and [0,2].
	// Areas: [0,11] = 46, [0,2] = 10, [1,11] = 42.
	DynamicBVH tree(0.0f);
	tree.insert(unitBoxAt(Vec3(0, 0, 0)), 0);
	tree.insert(unitBoxAt(Vec3(1, 0, 0)), 1);
	tree.insert(unitBoxAt(Vec3(10, 0, 0)), 2);
	EXPECT_TRUE(tree.validate());
	EXPECT_FLOAT_EQ(tree.areaRatio(), (46.0f + 10.0f) / 46.0f);	// not (46 + 42) / 46
}

TEST(DynamicBVHAreaRatio, SortedLineStaysCheap)
{
	// A balanced tree over a line has a ratio near its height; a list would be near n / 2.
	DynamicBVH tree;
	for (int i = 0; i < 1000; ++i)
		tree.insert(unitBoxAt(Vec3(2.0f * static_cast<float>(i), 0, 0)), static_cast<std::uint64_t>(i));
	EXPECT_LT(tree.areaRatio(), 60.0f);
}

TEST(DynamicBVHAreaRatio, RandomBoxesStayCheap)
{
	DynamicBVH tree;
	Random random(12);
	for (int i = 0; i < 1000; ++i)
		tree.insert(randomBox(random), static_cast<std::uint64_t>(i));
	EXPECT_LT(tree.areaRatio(), 200.0f);
}

// =============================================================================================
// move
// =============================================================================================

TEST(DynamicBVHMove, SmallMoveKeepsTheFatBox)
{
	DynamicBVH tree(0.5f);
	const ProxyId id = tree.insert(unitBoxAt(Vec3(0)), 7);
	const AABB fat = tree.fatAABB(id);

	EXPECT_FALSE(tree.move(id, unitBoxAt(Vec3(0.3f, -0.2f, 0.4f))));
	EXPECT_TRUE(boxNear(tree.fatAABB(id), fat));
	EXPECT_TRUE(tree.validate());
}

TEST(DynamicBVHMove, MoveToTheEdgeOfTheFatBoxIsStillInside)
{
	// Closed boxes: touching the fat box from inside is inside.
	DynamicBVH tree(0.5f);
	const ProxyId id = tree.insert(unitBoxAt(Vec3(0)), 0);
	EXPECT_FALSE(tree.move(id, unitBoxAt(Vec3(0.5f, 0, 0))));
	EXPECT_FALSE(tree.move(id, unitBoxAt(Vec3(-0.5f, -0.5f, -0.5f))));
}

TEST(DynamicBVHMove, LargeMoveReinserts)
{
	DynamicBVH tree(0.5f);
	const ProxyId id = tree.insert(unitBoxAt(Vec3(0)), 7);
	tree.insert(unitBoxAt(Vec3(10, 0, 0)), 8);
	const int nodes = tree.nodeCount();

	const AABB moved = unitBoxAt(Vec3(3, 0, 0));
	EXPECT_TRUE(tree.move(id, moved));
	EXPECT_TRUE(boxNear(tree.fatAABB(id), grown(moved, 0.5f)));
	EXPECT_EQ(tree.userData(id), 7u);		// same id, same data
	EXPECT_EQ(tree.proxyCount(), 2);
	EXPECT_EQ(tree.nodeCount(), nodes);
	EXPECT_TRUE(tree.validate());
}

TEST(DynamicBVHMove, GrowingBeyondTheFatBoxReinserts)
{
	// Same center, larger box: it no longer fits.
	DynamicBVH tree(0.5f);
	const ProxyId id = tree.insert(unitBoxAt(Vec3(0)), 0);
	const AABB bigger(Vec3(-1), Vec3(2));
	EXPECT_TRUE(tree.move(id, bigger));
	EXPECT_TRUE(boxNear(tree.fatAABB(id), grown(bigger, 0.5f)));
}

TEST(DynamicBVHMove, TheOnlyProxy)
{
	DynamicBVH tree;
	const ProxyId id = tree.insert(unitBoxAt(Vec3(0)), 3);
	EXPECT_TRUE(tree.move(id, unitBoxAt(Vec3(20, 0, 0))));
	EXPECT_TRUE(tree.validate());
	EXPECT_EQ(tree.height(), 0);
	EXPECT_EQ(tree.userData(id), 3u);
}

TEST(DynamicBVHMove, ShrinkingInsideTheFatBoxDoesNothing)
{
	// A smaller box inside the fat box: no re-insertion, even if the fat box is now loose.
	DynamicBVH tree(0.1f);
	const ProxyId id = tree.insert(AABB(Vec3(0), Vec3(4)), 0);
	const AABB fat = tree.fatAABB(id);
	EXPECT_FALSE(tree.move(id, AABB(Vec3(1), Vec3(2))));
	EXPECT_TRUE(boxNear(tree.fatAABB(id), fat));
}

TEST(DynamicBVHMove, RandomWalk)
{
	// 200 objects wandering around: mostly small steps, sometimes a jump.
	DynamicBVH tree(0.2f);
	Random random(13);
	std::map<ProxyId, AABB> exact;
	for (std::uint64_t i = 0; i < 200; ++i)
	{
		const AABB box = randomBox(random);
		exact[tree.insert(box, i)] = box;
	}
	const int capacity = tree.nodeCapacity();

	int reinserted = 0;
	int kept = 0;
	for (int step = 0; step < 2000; ++step)
	{
		auto it = exact.begin();
		std::advance(it, random.next() % exact.size());
		const ProxyId id = it->first;
		const float jump = random.next() % 10 == 0 ? 20.0f : 0.15f;
		const Vec3 offset(random.uniform(-jump, jump), random.uniform(-jump, jump), random.uniform(-jump, jump));
		const AABB box(it->second.min + offset, it->second.max + offset);

		const AABB fatBefore = tree.fatAABB(id);
		const bool moved = tree.move(id, box);
		it->second = box;

		if (moved)
		{
			++reinserted;
			ASSERT_TRUE(boxNear(tree.fatAABB(id), grown(box, 0.2f))) << "step " << step;
		}
		else
		{
			++kept;
			ASSERT_TRUE(fatBefore.contains(box)) << "step " << step << ": kept a fat box that no longer fits";
			ASSERT_TRUE(boxNear(tree.fatAABB(id), fatBefore)) << "step " << step;
		}
		ASSERT_TRUE(tree.fatAABB(id).contains(box)) << "step " << step;
		ASSERT_TRUE(tree.validate()) << "step " << step;
	}

	EXPECT_GT(reinserted, 100);	// both cases must be exercised
	EXPECT_GT(kept, 100);
	EXPECT_EQ(tree.proxyCount(), 200);
	EXPECT_EQ(tree.nodeCapacity(), capacity);	// a move reuses its own nodes
	EXPECT_LE(tree.height(), maxHeight(200));
}

TEST(DynamicBVHMove, SweepingObjectsAcrossKeepsBalance)
{
	// Every object moves from left to right, one after the other: re-insertions in sorted order.
	DynamicBVH tree;
	std::vector<ProxyId> ids;
	for (int i = 0; i < 500; ++i)
		ids.push_back(tree.insert(unitBoxAt(Vec3(2.0f * static_cast<float>(i), 0, 0)), static_cast<std::uint64_t>(i)));
	for (std::size_t i = 0; i < ids.size(); ++i)
	{
		EXPECT_TRUE(tree.move(ids[i], unitBoxAt(Vec3(2000.0f + 2.0f * static_cast<float>(i), 0, 0))));
		ASSERT_TRUE(tree.validate()) << "move " << i;
	}
	EXPECT_LE(tree.height(), maxHeight(500));
}
