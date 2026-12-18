#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "Scene/Component.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

// ADR-0012, step 2: components.
//
//   class Component { node(), isPendingDestroy(), virtual onAttach / onEnable / onDisable /
//                     onStart / update(float) / fixedUpdate(float) / onDestroy, virtual
//                     destructor; not copyable };   (onStart, update, fixedUpdate: step 4)
//   template<typename T, typename... Args> T& Node::addComponent(Args&&... args);
//   template<typename T> T* Node::getComponent();          (+ const)
//   template<typename T> std::vector<T*> Node::getComponents();
//   void Node::removeComponent(Component& component);       deferred until flushDestroyed()
//   std::size_t Node::componentCount() const;
//   using Requires = std::tuple<A, B>;                       in a component class
//
// The order of the callbacks is checked with a shared log.

namespace {
	using lattice::scene::Component;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using Log = std::vector<std::string>;

	// Records every callback as "name:callback" in a log shared by the test.
	class Recorder : public Component {
	public:
		Recorder(Log& log, std::string name) : _log(&log), _name(std::move(name)) {}
		~Recorder() override { _log->push_back(_name + ":~"); }

		void onAttach() override { _log->push_back(_name + ":attach"); }
		void onEnable() override { _log->push_back(_name + ":enable"); }
		void onDisable() override { _log->push_back(_name + ":disable"); }
		void onDestroy() override { _log->push_back(_name + ":destroy"); }

		const std::string& name() const { return _name; }

	private:
		Log* _log;
		std::string _name;
	};

	// For getComponent with inheritance.
	class Collider : public Component {};
	class SphereCollider : public Collider {
	public:
		explicit SphereCollider(float r = 1.0f) : radius(r) {}
		float radius;
	};
	class BoxCollider : public Collider {};
	class Health : public Component {
	public:
		Health(int value, int maximum) : hp(value), maxHp(maximum) {}
		int hp;
		int maxHp;
	};

	// For Requires: C requires B, which requires A. RequiresTwo requires A and E.
	class RequiredA : public Component {};
	class RequiredB : public Component {
	public:
		using Requires = std::tuple<RequiredA>;
	};
	class RequiredC : public Component {
	public:
		using Requires = std::tuple<RequiredB>;
	};
	class RequiredE : public Component {};
	class RequiresTwo : public Component {
	public:
		using Requires = std::tuple<RequiredA, RequiredE>;
	};

	// Records the order in which required components are attached.
	Log* g_order = nullptr;
	class OrderA : public Component {
	public:
		void onAttach() override { g_order->push_back("A"); }
	};
	class OrderB : public Component {
	public:
		using Requires = std::tuple<OrderA>;
		void onAttach() override { g_order->push_back("B"); }
	};
}

static_assert(!std::is_copy_constructible_v<Component>);
static_assert(!std::is_copy_assignable_v<Component>);
static_assert(std::has_virtual_destructor_v<Component>);
static_assert(std::is_same_v<decltype(std::declval<Node&>().addComponent<Health>(1, 2)), Health&>);
static_assert(std::is_same_v<decltype(std::declval<Node&>().getComponent<Health>()), Health*>);
static_assert(std::is_same_v<decltype(std::declval<const Node&>().getComponent<Health>()), const Health*>);
static_assert(std::is_same_v<decltype(std::declval<Node&>().getComponents<Health>()), std::vector<Health*>>);

// =============================================================================================
// addComponent, getComponent
// =============================================================================================

TEST(Component, NewNodeHasNoComponent)
{
	Scene scene;
	Node& node = scene.createNode("A");
	EXPECT_EQ(node.componentCount(), 0u);
	EXPECT_EQ(node.getComponent<Health>(), nullptr);
	EXPECT_TRUE(node.getComponents<Health>().empty());
}

TEST(Component, AddForwardsTheArguments)
{
	Scene scene;
	Node& node = scene.createNode("A");
	Health& health = node.addComponent<Health>(80, 100);
	EXPECT_EQ(health.hp, 80);
	EXPECT_EQ(health.maxHp, 100);
	EXPECT_EQ(&health.node(), &node);
	EXPECT_EQ(node.componentCount(), 1u);
	EXPECT_EQ(node.getComponent<Health>(), &health);
}

TEST(Component, GetFromAConstNode)
{
	Scene scene;
	Node& node = scene.createNode("A");
	Health& health = node.addComponent<Health>(1, 1);
	const Node& constNode = node;
	EXPECT_EQ(constNode.getComponent<Health>(), &health);
	EXPECT_EQ(&constNode.getComponent<Health>()->node(), &node);
}

TEST(Component, GetFindsDerivedClasses)
{
	// ADR-0012, section 6: getComponent<Collider> finds a SphereCollider.
	Scene scene;
	Node& node = scene.createNode("A");
	node.addComponent<Health>(1, 1);
	SphereCollider& sphere = node.addComponent<SphereCollider>(2.0f);
	EXPECT_EQ(node.getComponent<Collider>(), &sphere);
	EXPECT_EQ(node.getComponent<SphereCollider>(), &sphere);
	EXPECT_EQ(node.getComponent<BoxCollider>(), nullptr);
	EXPECT_EQ(node.getComponent<Component>(), node.getComponents<Component>()[0]);
}

TEST(Component, GetReturnsTheFirstOne)
{
	Scene scene;
	Node& node = scene.createNode("A");
	BoxCollider& box = node.addComponent<BoxCollider>();
	node.addComponent<SphereCollider>();
	EXPECT_EQ(node.getComponent<Collider>(), &box);
}

TEST(Component, SeveralOfTheSameType)
{
	Scene scene;
	Node& node = scene.createNode("A");
	Health& first = node.addComponent<Health>(1, 1);
	Health& second = node.addComponent<Health>(2, 2);
	EXPECT_NE(&first, &second);
	EXPECT_EQ(node.componentCount(), 2u);
	EXPECT_EQ(node.getComponents<Health>(), (std::vector<Health*>{ &first, &second }));
}

TEST(Component, GetComponentsKeepsTheOrderAndFilters)
{
	Scene scene;
	Node& node = scene.createNode("A");
	SphereCollider& s1 = node.addComponent<SphereCollider>();
	node.addComponent<Health>(1, 1);
	BoxCollider& b = node.addComponent<BoxCollider>();
	SphereCollider& s2 = node.addComponent<SphereCollider>();
	EXPECT_EQ(node.getComponents<Collider>(), (std::vector<Collider*>{ &s1, &b, &s2 }));
	EXPECT_EQ(node.getComponents<SphereCollider>(), (std::vector<SphereCollider*>{ &s1, &s2 }));
	EXPECT_EQ(node.getComponents<Component>().size(), 4u);
}

TEST(Component, ComponentsStayAtTheirAddressWhenMoreAreAdded)
{
	Scene scene;
	Node& node = scene.createNode("A");
	Health& first = node.addComponent<Health>(7, 7);
	for (int i = 0; i < 100; ++i)
		node.addComponent<BoxCollider>();
	EXPECT_EQ(node.getComponent<Health>(), &first);
	EXPECT_EQ(first.hp, 7);
}

TEST(Component, ComponentsAreKeptPerNode)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B");
	a.addComponent<Health>(1, 1);
	EXPECT_EQ(b.getComponent<Health>(), nullptr);
	b.addComponent<SphereCollider>();
	EXPECT_EQ(a.getComponent<Collider>(), nullptr);
}

// =============================================================================================
// Requires
// =============================================================================================

TEST(Component, RequiredComponentIsAddedFirst)
{
	Scene scene;
	Node& node = scene.createNode("A");
	RequiredB& b = node.addComponent<RequiredB>();
	ASSERT_NE(node.getComponent<RequiredA>(), nullptr);
	EXPECT_EQ(node.componentCount(), 2u);
	EXPECT_EQ(node.getComponents<Component>()[0], node.getComponent<RequiredA>());	// A before B
	EXPECT_EQ(node.getComponents<Component>()[1], &b);
}

TEST(Component, RequiredComponentAlreadyThereIsNotDuplicated)
{
	Scene scene;
	Node& node = scene.createNode("A");
	RequiredA& a = node.addComponent<RequiredA>();
	node.addComponent<RequiredB>();
	EXPECT_EQ(node.getComponents<RequiredA>(), (std::vector<RequiredA*>{ &a }));
}

TEST(Component, RequiresIsRecursive)
{
	Scene scene;
	Node& node = scene.createNode("A");
	node.addComponent<RequiredC>();
	EXPECT_NE(node.getComponent<RequiredA>(), nullptr);
	EXPECT_NE(node.getComponent<RequiredB>(), nullptr);
	EXPECT_EQ(node.componentCount(), 3u);
}

TEST(Component, RequiresSeveralTypes)
{
	Scene scene;
	Node& node = scene.createNode("A");
	node.addComponent<RequiresTwo>();
	EXPECT_NE(node.getComponent<RequiredA>(), nullptr);
	EXPECT_NE(node.getComponent<RequiredE>(), nullptr);
	EXPECT_EQ(node.componentCount(), 3u);
}

TEST(Component, RequiredComponentIsAttachedBeforeTheOneThatNeedsIt)
{
	Log order;
	g_order = &order;
	Scene scene;
	scene.createNode("A").addComponent<OrderB>();
	EXPECT_EQ(order, (Log{ "A", "B" }));
	g_order = nullptr;
}

// =============================================================================================
// Callbacks: attach, enable, disable
// =============================================================================================

TEST(Component, AddToAnActiveNode)
{
	Log log;
	Scene scene;
	scene.createNode("A").addComponent<Recorder>(log, "r");
	EXPECT_EQ(log, (Log{ "r:attach", "r:enable" }));
}

TEST(Component, AddToAnInactiveNode)
{
	Log log;
	Scene scene;
	Node& node = scene.createNode("A");
	node.setActive(false);
	node.addComponent<Recorder>(log, "r");
	EXPECT_EQ(log, (Log{ "r:attach" }));

	node.setActive(true);
	EXPECT_EQ(log, (Log{ "r:attach", "r:enable" }));
}

TEST(Component, SetActiveCallsDisableThenEnable)
{
	Log log;
	Scene scene;
	Node& node = scene.createNode("A");
	node.addComponent<Recorder>(log, "r1");
	node.addComponent<Recorder>(log, "r2");
	log.clear();

	node.setActive(false);
	EXPECT_EQ(log, (Log{ "r1:disable", "r2:disable" }));	// order of attachment
	log.clear();
	node.setActive(true);
	EXPECT_EQ(log, (Log{ "r1:enable", "r2:enable" }));
}

TEST(Component, SetActiveWithoutChangeCallsNothing)
{
	Log log;
	Scene scene;
	Node& node = scene.createNode("A");
	node.addComponent<Recorder>(log, "r");
	log.clear();
	node.setActive(true);
	EXPECT_TRUE(log.empty());
	node.setActive(false);
	log.clear();
	node.setActive(false);
	EXPECT_TRUE(log.empty());
}

TEST(Component, DeactivatingAParentDisablesTheSubtreeParentsFirst)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	Node& c = scene.createNode("C", b);
	a.addComponent<Recorder>(log, "a");
	b.addComponent<Recorder>(log, "b");
	c.addComponent<Recorder>(log, "c");
	log.clear();

	a.setActive(false);
	EXPECT_EQ(log, (Log{ "a:disable", "b:disable", "c:disable" }));
	log.clear();
	a.setActive(true);
	EXPECT_EQ(log, (Log{ "a:enable", "b:enable", "c:enable" }));
}

TEST(Component, ChildInactiveByItselfIsNotNotified)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	Node& c = scene.createNode("C", b);
	a.addComponent<Recorder>(log, "a");
	b.addComponent<Recorder>(log, "b");
	c.addComponent<Recorder>(log, "c");
	b.setActive(false);
	log.clear();

	a.setActive(false);
	EXPECT_EQ(log, (Log{ "a:disable" }));	// b and c were already inactive
	log.clear();
	a.setActive(true);
	EXPECT_EQ(log, (Log{ "a:enable" }));
}

TEST(Component, DeactivatingAChildDoesNotTouchItsParent)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	a.addComponent<Recorder>(log, "a");
	b.addComponent<Recorder>(log, "b");
	log.clear();
	b.setActive(false);
	EXPECT_EQ(log, (Log{ "b:disable" }));
}

TEST(Component, MovingUnderAnInactiveParentDisables)
{
	Log log;
	Scene scene;
	Node& off = scene.createNode("Off");
	off.setActive(false);
	Node& x = scene.createNode("x");
	Node& y = scene.createNode("y", x);
	x.addComponent<Recorder>(log, "x");
	y.addComponent<Recorder>(log, "y");
	log.clear();

	x.setParent(off);
	EXPECT_EQ(log, (Log{ "x:disable", "y:disable" }));
	log.clear();
	x.setParent(scene.root());
	EXPECT_EQ(log, (Log{ "x:enable", "y:enable" }));
}

TEST(Component, MovingBetweenTwoActiveParentsCallsNothing)
{
	Log log;
	Scene scene;
	Node& p = scene.createNode("P");
	Node& q = scene.createNode("Q");
	Node& x = scene.createNode("x", p);
	x.addComponent<Recorder>(log, "x");
	log.clear();
	x.setParent(q);
	EXPECT_TRUE(log.empty());
}

// =============================================================================================
// removeComponent and destruction
// =============================================================================================

TEST(Component, RemoveIsDeferredUntilTheFlush)
{
	Log log;
	Scene scene;
	Node& node = scene.createNode("A");
	Recorder& r = node.addComponent<Recorder>(log, "r");
	log.clear();

	node.removeComponent(r);
	EXPECT_TRUE(log.empty());
	EXPECT_TRUE(r.isPendingDestroy());
	EXPECT_EQ(node.getComponent<Recorder>(), &r);	// still there
	EXPECT_EQ(node.componentCount(), 1u);

	scene.flushDestroyed();
	EXPECT_EQ(log, (Log{ "r:disable", "r:destroy", "r:~" }));
	EXPECT_EQ(node.getComponent<Recorder>(), nullptr);
	EXPECT_EQ(node.componentCount(), 0u);
	EXPECT_TRUE(scene.validate());
}

TEST(Component, RemoveFromAnInactiveNodeSkipsDisable)
{
	Log log;
	Scene scene;
	Node& node = scene.createNode("A");
	Recorder& r = node.addComponent<Recorder>(log, "r");
	node.setActive(false);
	log.clear();
	node.removeComponent(r);
	scene.flushDestroyed();
	EXPECT_EQ(log, (Log{ "r:destroy", "r:~" }));
}

TEST(Component, RemoveOneOfSeveral)
{
	Log log;
	Scene scene;
	Node& node = scene.createNode("A");
	Recorder& r1 = node.addComponent<Recorder>(log, "r1");
	Recorder& r2 = node.addComponent<Recorder>(log, "r2");
	Recorder& r3 = node.addComponent<Recorder>(log, "r3");
	node.removeComponent(r2);
	scene.flushDestroyed();
	EXPECT_EQ(node.getComponents<Recorder>(), (std::vector<Recorder*>{ &r1, &r3 }));	// order kept
	EXPECT_EQ(r1.name(), "r1");
}

TEST(Component, RemoveTwiceBeforeTheFlush)
{
	Log log;
	Scene scene;
	Node& node = scene.createNode("A");
	Recorder& r = node.addComponent<Recorder>(log, "r");
	log.clear();
	node.removeComponent(r);
	node.removeComponent(r);
	scene.flushDestroyed();
	EXPECT_EQ(log, (Log{ "r:disable", "r:destroy", "r:~" }));
}

TEST(Component, RemoveThenDestroyTheNode)
{
	Log log;
	Scene scene;
	Node& node = scene.createNode("A");
	Recorder& r = node.addComponent<Recorder>(log, "r");
	log.clear();
	node.removeComponent(r);
	scene.destroy(node);
	scene.flushDestroyed();
	EXPECT_EQ(log, (Log{ "r:disable", "r:destroy", "r:~" }));	// once
}

TEST(Component, DestroyingANodeDestroysItsComponentsInReverseOrder)
{
	Log log;
	Scene scene;
	Node& node = scene.createNode("A");
	Recorder& r1 = node.addComponent<Recorder>(log, "r1");
	node.addComponent<Recorder>(log, "r2");
	log.clear();

	scene.destroy(node);
	EXPECT_TRUE(log.empty());
	EXPECT_TRUE(r1.isPendingDestroy());
	scene.flushDestroyed();
	EXPECT_EQ(log, (Log{ "r2:disable", "r2:destroy", "r2:~", "r1:disable", "r1:destroy", "r1:~" }));
}

TEST(Component, DestroyingASubtreeGoesChildrenFirst)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	a.addComponent<Recorder>(log, "a");
	b.addComponent<Recorder>(log, "b");
	log.clear();
	scene.destroy(a);
	scene.flushDestroyed();
	EXPECT_EQ(log, (Log{ "b:disable", "b:destroy", "b:~", "a:disable", "a:destroy", "a:~" }));
}

TEST(Component, DestroyingAnInactiveNodeSkipsDisable)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	a.addComponent<Recorder>(log, "a");
	a.setActive(false);
	log.clear();
	scene.destroy(a);
	scene.flushDestroyed();
	EXPECT_EQ(log, (Log{ "a:destroy", "a:~" }));
}

TEST(Component, DestroyingTheSceneDestroysEveryComponent)
{
	Log log;
	{
		Scene scene;
		Node& a = scene.createNode("A");
		Node& b = scene.createNode("B", a);
		a.addComponent<Recorder>(log, "a");
		b.addComponent<Recorder>(log, "b");
		log.clear();
	}
	// Children first, as for a flush; every component gets its onDestroy before being deleted.
	EXPECT_EQ(log, (Log{ "b:disable", "b:destroy", "b:~", "a:disable", "a:destroy", "a:~" }));
}

TEST(Component, DestroyingTheSceneWithPendingRemovals)
{
	Log log;
	{
		Scene scene;
		Node& a = scene.createNode("A");
		Recorder& r = a.addComponent<Recorder>(log, "r");
		a.removeComponent(r);
		scene.destroy(a);
		log.clear();
	}
	EXPECT_EQ(log, (Log{ "r:disable", "r:destroy", "r:~" }));	// exactly once
}
