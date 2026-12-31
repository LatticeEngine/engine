#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <type_traits>
#include <vector>

#include "Scene/Node.h"
#include "Scene/NodeHandle.h"
#include "Scene/Scene.h"

// ADR-0012, step 1: Scene, Node, NodeHandle, root, hierarchy, deferred destruction, active state.
//
//   Scene:  root(), createNode(name), createNode(name, parent), isValid(handle), get(handle),
//           destroy(node), flushDestroyed(), nodeCount(), validate()
//   Node:   handle(), scene(), name(), setName(), isRoot(), parent(), childCount(), child(i),
//           children(), findChild(name), isDescendantOf(other), setParent(newParent),
//           isPendingDestroy(), setActive(), activeSelf(), isActiveInHierarchy()
//   NodeHandle: { index, generation }, ==, NodeHandle{} is never valid

namespace {
	using lattice::scene::Node;
	using lattice::scene::NodeHandle;
	using lattice::scene::Scene;

	std::vector<std::string> childNames(const Node& node)
	{
		std::vector<std::string> names;
		for (std::size_t i = 0; i < node.childCount(); ++i)
			names.push_back(node.child(i).name());
		return names;
	}

	// Small deterministic generator (the same on every compiler).
	class Random {
	public:
		explicit Random(std::uint32_t seed) : state(seed) {}
		std::uint32_t next()
		{
			state = state * 1664525u + 1013904223u;
			return state >> 8;
		}
		std::size_t below(std::size_t n) { return static_cast<std::size_t>(next()) % n; }

	private:
		std::uint32_t state;
	};
}

static_assert(!std::is_copy_constructible_v<Scene>);
static_assert(!std::is_copy_assignable_v<Scene>);
static_assert(!std::is_copy_constructible_v<Node>);
static_assert(!std::is_copy_assignable_v<Node>);
static_assert(std::is_same_v<decltype(NodeHandle{}.index), std::uint32_t>);
static_assert(std::is_same_v<decltype(NodeHandle{}.generation), std::uint32_t>);

// =============================================================================================
// Root and creation
// =============================================================================================

TEST(Scene, NewSceneHasOnlyTheRoot)
{
	Scene scene;
	EXPECT_TRUE(scene.validate());
	EXPECT_EQ(scene.nodeCount(), 1u);
	const Node& root = scene.root();
	EXPECT_TRUE(root.isRoot());
	EXPECT_EQ(root.parent(), nullptr);
	EXPECT_EQ(root.name(), "Root");
	EXPECT_EQ(root.childCount(), 0u);
	EXPECT_TRUE(scene.isValid(root.handle()));
	EXPECT_EQ(&root.scene(), &scene);
}

TEST(Scene, CreateUnderTheRoot)
{
	Scene scene;
	Node& a = scene.createNode("A");
	EXPECT_TRUE(scene.validate());
	EXPECT_EQ(a.name(), "A");
	EXPECT_FALSE(a.isRoot());
	EXPECT_EQ(a.parent(), &scene.root());
	EXPECT_EQ(scene.root().childCount(), 1u);
	EXPECT_EQ(&scene.root().child(0), &a);
	EXPECT_EQ(scene.nodeCount(), 2u);
}

TEST(Scene, CreateUnderAParent)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	EXPECT_TRUE(scene.validate());
	EXPECT_EQ(b.parent(), &a);
	EXPECT_EQ(a.childCount(), 1u);
	EXPECT_EQ(scene.root().childCount(), 1u);	// only A
}

TEST(Scene, ChildrenKeepCreationOrder)
{
	Scene scene;
	Node& parent = scene.createNode("P");
	for (const char* name : { "c", "a", "d", "b" })
		scene.createNode(name, parent);
	EXPECT_EQ(childNames(parent), (std::vector<std::string>{ "c", "a", "d", "b" }));
	ASSERT_EQ(parent.children().size(), 4u);
	EXPECT_EQ(parent.children()[1], parent.child(1).handle());
}

TEST(Scene, SetName)
{
	Scene scene;
	Node& a = scene.createNode("A");
	a.setName("Player");
	EXPECT_EQ(a.name(), "Player");
}

TEST(Scene, EmptyAndDuplicateNamesAreAllowed)
{
	Scene scene;
	scene.createNode("");
	scene.createNode("Enemy");
	scene.createNode("Enemy");
	EXPECT_TRUE(scene.validate());
	EXPECT_EQ(scene.root().childCount(), 3u);
}

// =============================================================================================
// Handles
// =============================================================================================

TEST(Scene, NullHandleIsNeverValid)
{
	Scene scene;
	EXPECT_FALSE(scene.isValid(NodeHandle{}));
	EXPECT_EQ(scene.get(NodeHandle{}), nullptr);
}

TEST(Scene, HandleFindsItsNode)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B");
	EXPECT_NE(a.handle(), b.handle());
	EXPECT_EQ(scene.get(a.handle()), &a);
	EXPECT_EQ(scene.get(b.handle()), &b);
	const Scene& constScene = scene;
	EXPECT_EQ(constScene.get(a.handle()), &a);
}

TEST(Scene, HandleFromAnotherSceneSlotOutOfRange)
{
	// A handle with an index the scene never had is invalid, not a crash.
	Scene scene;
	EXPECT_FALSE(scene.isValid(NodeHandle{ 1000, 1 }));
	EXPECT_EQ(scene.get(NodeHandle{ 1000, 1 }), nullptr);
}

TEST(Scene, ReferencesStayValidWhileTheSceneGrows)
{
	// ADR-0012, section 3: each node is its own allocation.
	Scene scene;
	Node& first = scene.createNode("first");
	for (int i = 0; i < 1000; ++i)
		scene.createNode("n" + std::to_string(i));
	EXPECT_EQ(scene.get(first.handle()), &first);
	EXPECT_EQ(first.name(), "first");
}

// =============================================================================================
// Hierarchy
// =============================================================================================

TEST(Scene, SetParentMovesTheSubtree)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B");
	Node& c = scene.createNode("C", a);
	Node& d = scene.createNode("D", c);

	c.setParent(b);
	EXPECT_TRUE(scene.validate());
	EXPECT_EQ(c.parent(), &b);
	EXPECT_EQ(d.parent(), &c);	// comes along
	EXPECT_EQ(a.childCount(), 0u);
	EXPECT_EQ(b.childCount(), 1u);
	EXPECT_TRUE(d.isDescendantOf(b));
	EXPECT_FALSE(d.isDescendantOf(a));
}

TEST(Scene, SetParentAppendsAtTheEnd)
{
	Scene scene;
	Node& p = scene.createNode("P");
	Node& q = scene.createNode("Q");
	scene.createNode("x", p);
	scene.createNode("y", p);
	Node& z = scene.createNode("z", q);
	z.setParent(p);
	EXPECT_EQ(childNames(p), (std::vector<std::string>{ "x", "y", "z" }));
}

TEST(Scene, SetParentToTheSameParentDoesNothing)
{
	Scene scene;
	Node& p = scene.createNode("P");
	Node& x = scene.createNode("x", p);
	scene.createNode("y", p);
	x.setParent(p);
	EXPECT_EQ(childNames(p), (std::vector<std::string>{ "x", "y" }));
	EXPECT_TRUE(scene.validate());
}

TEST(Scene, SetParentBackToTheRoot)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	b.setParent(scene.root());
	EXPECT_EQ(b.parent(), &scene.root());
	EXPECT_EQ(scene.root().childCount(), 2u);
	EXPECT_TRUE(scene.validate());
}

TEST(Scene, IsDescendantOf)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	Node& c = scene.createNode("C", b);
	Node& other = scene.createNode("Other");
	EXPECT_TRUE(c.isDescendantOf(a));
	EXPECT_TRUE(c.isDescendantOf(b));
	EXPECT_TRUE(c.isDescendantOf(scene.root()));
	EXPECT_FALSE(a.isDescendantOf(c));
	EXPECT_FALSE(c.isDescendantOf(other));
	EXPECT_FALSE(a.isDescendantOf(a));	// strict
}

TEST(Scene, FindChild)
{
	Scene scene;
	Node& p = scene.createNode("P");
	Node& gun = scene.createNode("Gun", p);
	scene.createNode("Gun", p);	// duplicate: the first one is returned
	scene.createNode("Barrel", gun);
	EXPECT_EQ(p.findChild("Gun"), &gun);
	EXPECT_EQ(p.findChild("Barrel"), nullptr);	// direct children only
	EXPECT_EQ(p.findChild("Missing"), nullptr);
}

// =============================================================================================
// Deferred destruction
// =============================================================================================

TEST(Scene, DestroyIsDeferredUntilTheFlush)
{
	Scene scene;
	Node& a = scene.createNode("A");
	const NodeHandle handle = a.handle();

	scene.destroy(a);
	EXPECT_TRUE(a.isPendingDestroy());
	EXPECT_TRUE(scene.isValid(handle));		// still there
	EXPECT_EQ(scene.root().childCount(), 1u);
	EXPECT_EQ(scene.nodeCount(), 2u);
	EXPECT_TRUE(scene.validate());

	scene.flushDestroyed();
	EXPECT_FALSE(scene.isValid(handle));
	EXPECT_EQ(scene.get(handle), nullptr);
	EXPECT_EQ(scene.root().childCount(), 0u);
	EXPECT_EQ(scene.nodeCount(), 1u);
	EXPECT_TRUE(scene.validate());
}

TEST(Scene, DestroyTakesTheWholeSubtree)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	Node& c = scene.createNode("C", b);
	Node& keep = scene.createNode("Keep");
	const NodeHandle hb = b.handle();
	const NodeHandle hc = c.handle();

	scene.destroy(a);
	EXPECT_TRUE(b.isPendingDestroy());
	EXPECT_TRUE(c.isPendingDestroy());
	EXPECT_FALSE(keep.isPendingDestroy());

	scene.flushDestroyed();
	EXPECT_FALSE(scene.isValid(hb));
	EXPECT_FALSE(scene.isValid(hc));
	EXPECT_TRUE(scene.isValid(keep.handle()));
	EXPECT_EQ(scene.nodeCount(), 2u);
	EXPECT_TRUE(scene.validate());
}

TEST(Scene, DestroyAChildKeepsTheParent)
{
	Scene scene;
	Node& p = scene.createNode("P");
	scene.createNode("x", p);
	Node& y = scene.createNode("y", p);
	scene.createNode("z", p);
	scene.destroy(y);
	scene.flushDestroyed();
	EXPECT_EQ(childNames(p), (std::vector<std::string>{ "x", "z" }));	// order kept
	EXPECT_TRUE(scene.validate());
}

TEST(Scene, DestroyTwiceBeforeTheFlush)
{
	Scene scene;
	Node& a = scene.createNode("A");
	scene.createNode("B", a);
	scene.destroy(a);
	scene.destroy(a);
	scene.flushDestroyed();
	EXPECT_EQ(scene.nodeCount(), 1u);
	EXPECT_TRUE(scene.validate());
}

TEST(Scene, DestroyAChildThenItsParent)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	scene.destroy(b);
	scene.destroy(a);
	scene.flushDestroyed();
	EXPECT_EQ(scene.nodeCount(), 1u);
	EXPECT_TRUE(scene.validate());
}

TEST(Scene, FlushWithNothingToDestroy)
{
	Scene scene;
	scene.createNode("A");
	scene.flushDestroyed();
	EXPECT_EQ(scene.nodeCount(), 2u);
	EXPECT_TRUE(scene.validate());
}

TEST(Scene, OldHandleNeverReachesAReusedSlot)
{
	// ADR-0012, section 3: the generation changes when the slot is freed.
	Scene scene;
	std::vector<NodeHandle> old;
	for (int i = 0; i < 20; ++i)
		old.push_back(scene.createNode("old").handle());
	for (const NodeHandle h : old)
		scene.destroy(*scene.get(h));
	scene.flushDestroyed();

	int reused = 0;
	for (int i = 0; i < 20; ++i)
	{
		const NodeHandle h = scene.createNode("new").handle();
		for (const NodeHandle o : old)
			if (o.index == h.index)
			{
				++reused;
				EXPECT_NE(o.generation, h.generation);
			}
	}
	EXPECT_GT(reused, 0);	// slots are reused
	for (const NodeHandle o : old)
		EXPECT_FALSE(scene.isValid(o));
	EXPECT_TRUE(scene.validate());
}

TEST(Scene, CreateAfterDestroyingEverything)
{
	Scene scene;
	for (int round = 0; round < 3; ++round)
	{
		for (int i = 0; i < 10; ++i)
			scene.createNode("n", scene.createNode("parent"));
		while (scene.root().childCount() > 0)
		{
			scene.destroy(scene.root().child(0));
			scene.flushDestroyed();
		}
		EXPECT_EQ(scene.nodeCount(), 1u);
		EXPECT_TRUE(scene.validate());
	}
}

// =============================================================================================
// Active state
// =============================================================================================

TEST(Scene, ActiveByDefault)
{
	Scene scene;
	Node& a = scene.createNode("A");
	EXPECT_TRUE(a.activeSelf());
	EXPECT_TRUE(a.isActiveInHierarchy());
	EXPECT_TRUE(scene.root().isActiveInHierarchy());
}

TEST(Scene, InactiveParentDeactivatesTheSubtree)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	Node& c = scene.createNode("C", b);

	a.setActive(false);
	EXPECT_FALSE(a.activeSelf());
	EXPECT_FALSE(a.isActiveInHierarchy());
	EXPECT_TRUE(b.activeSelf());				// its own flag is untouched
	EXPECT_FALSE(b.isActiveInHierarchy());
	EXPECT_FALSE(c.isActiveInHierarchy());

	a.setActive(true);
	EXPECT_TRUE(c.isActiveInHierarchy());
}

TEST(Scene, ChildInactiveItselfStaysInactive)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	b.setActive(false);
	a.setActive(false);
	a.setActive(true);
	EXPECT_TRUE(a.isActiveInHierarchy());
	EXPECT_FALSE(b.isActiveInHierarchy());
}

TEST(Scene, ReparentingChangesTheActiveState)
{
	Scene scene;
	Node& off = scene.createNode("Off");
	Node& on = scene.createNode("On");
	Node& x = scene.createNode("x", on);
	off.setActive(false);

	x.setParent(off);
	EXPECT_FALSE(x.isActiveInHierarchy());
	x.setParent(on);
	EXPECT_TRUE(x.isActiveInHierarchy());
}

TEST(Scene, CreatedUnderAnInactiveParent)
{
	Scene scene;
	Node& off = scene.createNode("Off");
	off.setActive(false);
	Node& x = scene.createNode("x", off);
	EXPECT_TRUE(x.activeSelf());
	EXPECT_FALSE(x.isActiveInHierarchy());
}

// =============================================================================================
// Random operations against a reference model
// =============================================================================================

TEST(Scene, RandomOperationsMatchAModel)
{
	// The model: for each live handle, its parent and its ordered children.
	Scene scene;
	Random random(51);
	std::map<std::uint64_t, NodeHandle> parentOf;
	std::map<std::uint64_t, std::vector<NodeHandle>> childrenOf;
	auto key = [](NodeHandle h) { return (static_cast<std::uint64_t>(h.index) << 32) | h.generation; };

	std::vector<NodeHandle> live{ scene.root().handle() };
	childrenOf[key(scene.root().handle())] = {};

	auto isDescendant = [&](NodeHandle node, NodeHandle ancestor) {
		for (NodeHandle p = parentOf[key(node)]; !(p == NodeHandle{}); p = parentOf[key(p)])
			if (p == ancestor)
				return true;
		return false;
	};

	for (int step = 0; step < 1500; ++step)
	{
		const std::uint32_t op = random.next() % 10;
		if (op < 5 || live.size() < 3)
		{
			// Create under a random node.
			const NodeHandle parent = live[random.below(live.size())];
			const NodeHandle h = scene.createNode("n", *scene.get(parent)).handle();
			live.push_back(h);
			parentOf[key(h)] = parent;
			childrenOf[key(h)] = {};
			childrenOf[key(parent)].push_back(h);
		}
		else if (op < 8)
		{
			// Reparent a random non-root node, when it would not create a cycle.
			const NodeHandle node = live[1 + random.below(live.size() - 1)];
			const NodeHandle target = live[random.below(live.size())];
			if (target == node || isDescendant(target, node))
				continue;
			scene.get(node)->setParent(*scene.get(target));
			const NodeHandle oldParent = parentOf[key(node)];
			if (oldParent == target)
				continue;	// no change
			auto& siblings = childrenOf[key(oldParent)];
			siblings.erase(std::find(siblings.begin(), siblings.end(), node));
			childrenOf[key(target)].push_back(node);
			parentOf[key(node)] = target;
		}
		else
		{
			// Destroy a random non-root subtree, then flush.
			const NodeHandle node = live[1 + random.below(live.size() - 1)];
			scene.destroy(*scene.get(node));
			scene.flushDestroyed();

			std::vector<NodeHandle> doomed{ node };
			for (std::size_t i = 0; i < doomed.size(); ++i)
				for (const NodeHandle c : childrenOf[key(doomed[i])])
					doomed.push_back(c);
			auto& siblings = childrenOf[key(parentOf[key(node)])];
			siblings.erase(std::find(siblings.begin(), siblings.end(), node));
			for (const NodeHandle d : doomed)
			{
				ASSERT_FALSE(scene.isValid(d)) << "step " << step;
				live.erase(std::find(live.begin(), live.end(), d));
				childrenOf.erase(key(d));
				parentOf.erase(key(d));
			}
		}

		ASSERT_TRUE(scene.validate()) << "step " << step;
		ASSERT_EQ(scene.nodeCount(), live.size()) << "step " << step;
	}

	// Every live node has the model's parent and children, in order.
	for (const NodeHandle h : live)
	{
		const Node* node = scene.get(h);
		ASSERT_NE(node, nullptr);
		const NodeHandle expectedParent = parentOf[key(h)];
		if (expectedParent == NodeHandle{})
			EXPECT_EQ(node->parent(), nullptr);
		else
			EXPECT_EQ(node->parent(), scene.get(expectedParent));
		EXPECT_EQ(node->children(), childrenOf[key(h)]);
	}
}

TEST(SceneOrder, ANodeMovesAmongItsSiblings)
{
	lattice::scene::Scene scene;
	const auto names = [&scene] {
		std::string all;
		for (std::size_t i = 0; i < scene.root().childCount(); ++i)
			all += scene.root().child(i).name();
		return all;
	};
	lattice::scene::Node& a = scene.createNode("a");
	scene.createNode("b");
	lattice::scene::Node& c = scene.createNode("c");
	EXPECT_EQ(c.siblingIndex(), 2u);
	c.setSiblingIndex(0);
	EXPECT_EQ(names(), "cab");
	a.setSiblingIndex(99);
	EXPECT_EQ(names(), "cba");
	EXPECT_EQ(scene.root().siblingIndex(), 0u);
	EXPECT_TRUE(scene.validate());
}

TEST(SceneOrder, ANodeIsFoundByItsId)
{
	lattice::scene::Scene scene;
	lattice::scene::Node& node = scene.createNode("a");
	EXPECT_EQ(scene.findById(0), nullptr);	// the ones that have none
	node.setId(7);
	EXPECT_EQ(scene.findById(7), &node);
	EXPECT_EQ(scene.findById(8), nullptr);
	scene.destroy(node);
	EXPECT_EQ(scene.findById(7), nullptr);
}
