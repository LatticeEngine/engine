#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <type_traits>
#include <vector>

#include "Geometry/AABB.h"
#include "Geometry/DynamicBVH.h"
#include "GeometryTestHelpers.h"

// ADR-0011, step 1: node storage and free list, insert, remove, validate, accessors.
//
//   explicit DynamicBVH(float margin = 0.1f);
//   ProxyId insert(const AABB& box, std::uint64_t userData);
//   void remove(ProxyId id);
//   bool validate() const;           // structural invariants, false on failure
//   int height() const;              // 0 when empty or a single leaf
//   int proxyCount() const;
//   int nodeCount() const;           // live nodes: 2 * proxyCount() - 1, 0 when empty
//   int nodeCapacity() const;        // size of the node vector, live and free
//   float margin() const;
//   std::uint64_t userData(ProxyId id) const;
//   const AABB& fatAABB(ProxyId id) const;   // the box grown by margin on every side
//
// Balance, move and areaRatio (step 2) are in DynamicBVHBalanceTests.cpp.

namespace {
	using lattice::geometry::AABB;
	using lattice::geometry::DynamicBVH;
	using lattice::geometry::test::Random;
	using lattice::geometry::test::vecNear;
	using lattice::math::Vec3;
	using ProxyId = DynamicBVH::ProxyId;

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

	// What the tree should contain, kept on the side.
	struct Expected {
		AABB box;
		std::uint64_t userData;
	};

	// Checks the tree against the expected content: counts, invariants and every proxy.
	void expectContent(const DynamicBVH& tree, const std::map<ProxyId, Expected>& expected, const std::string& when)
	{
		ASSERT_TRUE(tree.validate()) << when;
		ASSERT_EQ(tree.proxyCount(), static_cast<int>(expected.size())) << when;
		EXPECT_EQ(tree.nodeCount(), expected.empty() ? 0 : 2 * static_cast<int>(expected.size()) - 1) << when;
		EXPECT_LE(tree.nodeCount(), tree.nodeCapacity()) << when;
		EXPECT_LE(tree.height(), expected.empty() ? 0 : static_cast<int>(expected.size()) - 1) << when;
		for (const auto& [id, e] : expected)
		{
			EXPECT_TRUE(boxNear(tree.fatAABB(id), grown(e.box, tree.margin()))) << when << ", proxy " << id;
			EXPECT_EQ(tree.userData(id), e.userData) << when << ", proxy " << id;
		}
	}
}

static_assert(std::is_same_v<ProxyId, std::int32_t>);
static_assert(DynamicBVH::NULL_PROXY == -1);

// =============================================================================================
// Empty tree, construction
// =============================================================================================

TEST(DynamicBVH, EmptyTree)
{
	const DynamicBVH tree;
	EXPECT_TRUE(tree.validate());
	EXPECT_EQ(tree.proxyCount(), 0);
	EXPECT_EQ(tree.nodeCount(), 0);
	EXPECT_EQ(tree.height(), 0);
}

TEST(DynamicBVH, DefaultMargin)
{
	EXPECT_FLOAT_EQ(DynamicBVH().margin(), 0.1f);
	EXPECT_FLOAT_EQ(DynamicBVH(0.5f).margin(), 0.5f);
	EXPECT_FLOAT_EQ(DynamicBVH(0.0f).margin(), 0.0f);
}

// =============================================================================================
// Insert
// =============================================================================================

TEST(DynamicBVH, InsertOne)
{
	DynamicBVH tree;
	const ProxyId id = tree.insert(AABB(Vec3(0, 0, 0), Vec3(1, 2, 3)), 42);
	EXPECT_NE(id, DynamicBVH::NULL_PROXY);
	EXPECT_GE(id, 0);
	EXPECT_TRUE(tree.validate());
	EXPECT_EQ(tree.proxyCount(), 1);
	EXPECT_EQ(tree.nodeCount(), 1);
	EXPECT_EQ(tree.height(), 0);		// a single leaf
	EXPECT_EQ(tree.userData(id), 42u);
}

TEST(DynamicBVH, InsertTwoMakesARoot)
{
	DynamicBVH tree;
	tree.insert(AABB(Vec3(0, 0, 0), Vec3(1, 1, 1)), 1);
	tree.insert(AABB(Vec3(5, 0, 0), Vec3(6, 1, 1)), 2);
	EXPECT_TRUE(tree.validate());
	EXPECT_EQ(tree.proxyCount(), 2);
	EXPECT_EQ(tree.nodeCount(), 3);		// two leaves and their parent
	EXPECT_EQ(tree.height(), 1);
}

TEST(DynamicBVH, FatBoxIsGrownByTheMargin)
{
	DynamicBVH tree(0.5f);
	const AABB box(Vec3(-1, 2, 3), Vec3(4, 5, 6));
	const ProxyId id = tree.insert(box, 0);
	EXPECT_TRUE(boxNear(tree.fatAABB(id), AABB(Vec3(-1.5f, 1.5f, 2.5f), Vec3(4.5f, 5.5f, 6.5f))));
}

TEST(DynamicBVH, ZeroMarginKeepsTheExactBox)
{
	DynamicBVH tree(0.0f);
	const AABB box(Vec3(-1, 2, 3), Vec3(4, 5, 6));
	EXPECT_TRUE(boxNear(tree.fatAABB(tree.insert(box, 0)), box));
}

TEST(DynamicBVH, PointBoxesAreAllowed)
{
	// An object of size zero (a particle, a sound source) still gets a box of size 2 * margin.
	DynamicBVH tree(0.25f);
	const ProxyId id = tree.insert(AABB(Vec3(1, 1, 1), Vec3(1, 1, 1)), 7);
	EXPECT_TRUE(boxNear(tree.fatAABB(id), AABB(Vec3(0.75f), Vec3(1.25f))));
	EXPECT_TRUE(tree.validate());
}

TEST(DynamicBVH, IdsAreDistinct)
{
	DynamicBVH tree;
	Random random(1);
	std::set<ProxyId> ids;
	for (int i = 0; i < 200; ++i)
		EXPECT_TRUE(ids.insert(tree.insert(randomBox(random), static_cast<std::uint64_t>(i))).second) << i;
}

TEST(DynamicBVH, UserDataKeepsAll64Bits)
{
	DynamicBVH tree;
	const std::uint64_t big = 0xFEDCBA9876543210ull;
	const ProxyId id = tree.insert(AABB(Vec3(0), Vec3(1)), big);
	EXPECT_EQ(tree.userData(id), big);
}

TEST(DynamicBVH, IdenticalBoxes)
{
	// Many objects at the same place: no sibling is better than another, the tree must still be valid.
	DynamicBVH tree;
	std::map<ProxyId, Expected> expected;
	const AABB box(Vec3(0), Vec3(1));
	for (std::uint64_t i = 0; i < 50; ++i)
		expected[tree.insert(box, i)] = { box, i };
	expectContent(tree, expected, "50 identical boxes");
}

TEST(DynamicBVH, ManyInserts)
{
	DynamicBVH tree;
	Random random(2);
	std::map<ProxyId, Expected> expected;
	for (std::uint64_t i = 0; i < 300; ++i)
	{
		const AABB box = randomBox(random);
		expected[tree.insert(box, i * 10)] = { box, i * 10 };
		ASSERT_TRUE(tree.validate()) << "after insert " << i;
	}
	expectContent(tree, expected, "300 inserts");
}

// =============================================================================================
// Remove
// =============================================================================================

TEST(DynamicBVH, RemoveTheOnlyProxy)
{
	DynamicBVH tree;
	tree.remove(tree.insert(AABB(Vec3(0), Vec3(1)), 0));
	EXPECT_TRUE(tree.validate());
	EXPECT_EQ(tree.proxyCount(), 0);
	EXPECT_EQ(tree.nodeCount(), 0);
	EXPECT_EQ(tree.height(), 0);
}

TEST(DynamicBVH, RemoveOneOfTwo)
{
	// The parent goes away and the sibling becomes the root.
	DynamicBVH tree;
	const ProxyId a = tree.insert(AABB(Vec3(0), Vec3(1)), 1);
	const ProxyId b = tree.insert(AABB(Vec3(5), Vec3(6)), 2);
	tree.remove(a);
	expectContent(tree, { { b, { AABB(Vec3(5), Vec3(6)), 2 } } }, "after removing a");
	EXPECT_EQ(tree.height(), 0);
}

TEST(DynamicBVH, RemoveEverythingInInsertionOrder)
{
	DynamicBVH tree;
	Random random(3);
	std::vector<ProxyId> ids;
	std::map<ProxyId, Expected> expected;
	for (std::uint64_t i = 0; i < 100; ++i)
	{
		const AABB box = randomBox(random);
		ids.push_back(tree.insert(box, i));
		expected[ids.back()] = { box, i };
	}
	for (const ProxyId id : ids)
	{
		tree.remove(id);
		expected.erase(id);
		expectContent(tree, expected, "after removing " + std::to_string(id));
	}
	EXPECT_EQ(tree.height(), 0);
}

TEST(DynamicBVH, RemoveEverythingInReverseOrder)
{
	DynamicBVH tree;
	Random random(4);
	std::vector<ProxyId> ids;
	for (std::uint64_t i = 0; i < 100; ++i)
		ids.push_back(tree.insert(randomBox(random), i));
	for (auto it = ids.rbegin(); it != ids.rend(); ++it)
	{
		tree.remove(*it);
		ASSERT_TRUE(tree.validate()) << "after removing " << *it;
	}
	EXPECT_EQ(tree.proxyCount(), 0);
	EXPECT_EQ(tree.nodeCount(), 0);
}

// =============================================================================================
// Free list
// =============================================================================================

TEST(DynamicBVH, FreedNodesAreReused)
{
	DynamicBVH tree;
	Random random(5);
	std::vector<ProxyId> ids;
	for (std::uint64_t i = 0; i < 64; ++i)
		ids.push_back(tree.insert(randomBox(random), i));
	const int capacity = tree.nodeCapacity();

	// Remove half, insert as many again: every node needed is a free one.
	for (std::size_t i = 0; i < ids.size(); i += 2)
		tree.remove(ids[i]);
	for (std::uint64_t i = 0; i < 32; ++i)
		tree.insert(randomBox(random), 1000 + i);

	EXPECT_TRUE(tree.validate());
	EXPECT_EQ(tree.proxyCount(), 64);
	EXPECT_EQ(tree.nodeCapacity(), capacity);
}

TEST(DynamicBVH, RemovedIdsAreReused)
{
	// ADR-0011, Consequences: ids are indices, and they get reused.
	DynamicBVH tree;
	Random random(6);
	std::set<ProxyId> removed;
	std::vector<ProxyId> ids;
	for (std::uint64_t i = 0; i < 20; ++i)
		ids.push_back(tree.insert(randomBox(random), i));
	for (std::size_t i = 0; i < 10; ++i)
	{
		tree.remove(ids[i]);
		removed.insert(ids[i]);
	}

	int reused = 0;
	for (std::uint64_t i = 0; i < 10; ++i)
		reused += removed.count(tree.insert(randomBox(random), i)) ? 1 : 0;
	EXPECT_GT(reused, 0);
}

TEST(DynamicBVH, EmptiedTreeCanBeFilledAgain)
{
	DynamicBVH tree;
	Random random(7);
	for (int round = 0; round < 3; ++round)
	{
		std::vector<ProxyId> ids;
		std::map<ProxyId, Expected> expected;
		for (std::uint64_t i = 0; i < 40; ++i)
		{
			const AABB box = randomBox(random);
			ids.push_back(tree.insert(box, i));
			expected[ids.back()] = { box, i };
		}
		expectContent(tree, expected, "round " + std::to_string(round));
		for (const ProxyId id : ids)
			tree.remove(id);
		EXPECT_TRUE(tree.validate());
		EXPECT_EQ(tree.proxyCount(), 0);
	}
}

// =============================================================================================
// Mixed operations
// =============================================================================================

TEST(DynamicBVH, RandomInsertsAndRemoves)
{
	DynamicBVH tree(0.2f);
	Random random(8);
	std::map<ProxyId, Expected> expected;
	std::uint64_t nextData = 0;
	for (int step = 0; step < 1000; ++step)
	{
		// Mostly inserts at first, then a balance of both.
		const bool insert = expected.empty() || random.next() % 100 < (step < 300 ? 80u : 50u);
		if (insert)
		{
			const AABB box = randomBox(random);
			const ProxyId id = tree.insert(box, nextData);
			ASSERT_FALSE(expected.count(id)) << "step " << step << ": id " << id << " is already in use";
			expected[id] = { box, nextData++ };
		}
		else
		{
			auto it = expected.begin();
			std::advance(it, random.next() % expected.size());
			tree.remove(it->first);
			expected.erase(it);
		}
		ASSERT_TRUE(tree.validate()) << "step " << step;
		ASSERT_EQ(tree.proxyCount(), static_cast<int>(expected.size())) << "step " << step;
	}
	expectContent(tree, expected, "after 1000 steps");
}
