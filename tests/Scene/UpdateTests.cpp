#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "Math/Vector.h"
#include "Scene/Component.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0012, step 4: the frame.
//
//   void Scene::update(float deltaTime)            start pass, update pass, updateTransforms, flush
//   void Scene::fixedUpdate(float fixedDeltaTime)  start pass, fixedUpdate pass, updateTransforms, flush
//   void Scene::updateTransforms()
//   const std::vector<Transform*>& Scene::changedTransforms() const
//
// Order: depth first, parent before children, components in the order they were added. Only nodes
// active in the hierarchy; components added or nodes created during a pass wait for the next one.

namespace {
	using lattice::math::Vec3;
	using lattice::scene::Component;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;
	using Log = std::vector<std::string>;

	// Logs start, update, fixedUpdate and destroy as "name:callback"; runs an optional action at
	// the end of its update or fixedUpdate, to change the scene in the middle of a pass.
	class Script : public Component {
	public:
		Script(Log& log, std::string name) : _log(&log), _name(std::move(name)) {}

		void onStart() override { _log->push_back(_name + ":start"); }
		void update(float deltaTime) override
		{
			_log->push_back(_name + ":update");
			lastDeltaTime = deltaTime;
			++updates;
			if (action)
				action();
		}
		void fixedUpdate(float fixedDeltaTime) override
		{
			_log->push_back(_name + ":fixed");
			lastFixedDeltaTime = fixedDeltaTime;
			if (action)
				action();
		}
		void onDestroy() override { _log->push_back(_name + ":destroy"); }

		std::function<void()> action;
		float lastDeltaTime = 0.0f;
		float lastFixedDeltaTime = 0.0f;
		int updates = 0;

	private:
		Log* _log;
		std::string _name;
	};

	// Moves its Transform along x by deltaTime, every update.
	class Mover : public Component {
	public:
		using Requires = std::tuple<Transform>;
		void update(float deltaTime) override
		{
			Transform& t = *node().transform();
			t.setPosition(t.position() + Vec3(deltaTime, 0.0f, 0.0f));
		}
	};

	bool contains(const std::vector<Transform*>& list, const Transform* t)
	{
		return std::find(list.begin(), list.end(), t) != list.end();
	}

	std::size_t indexOf(const std::vector<Transform*>& list, const Transform* t)
	{
		return static_cast<std::size_t>(std::find(list.begin(), list.end(), t) - list.begin());
	}
}

static_assert(std::is_same_v<decltype(std::declval<const Scene&>().changedTransforms()), const std::vector<Transform*>&>);

// =============================================================================================
// onStart and update
// =============================================================================================

TEST(Update, StartOnceThenUpdateEveryFrame)
{
	Log log;
	Scene scene;
	scene.createNode("A").addComponent<Script>(log, "a");
	scene.update(0.016f);
	scene.update(0.016f);
	scene.update(0.016f);
	EXPECT_EQ(log, (Log{ "a:start", "a:update", "a:update", "a:update" }));
}

TEST(Update, DeltaTimeIsPassedThrough)
{
	Log log;
	Scene scene;
	Script& s = scene.createNode("A").addComponent<Script>(log, "a");
	scene.update(0.25f);
	EXPECT_FLOAT_EQ(s.lastDeltaTime, 0.25f);
	scene.fixedUpdate(0.02f);
	EXPECT_FLOAT_EQ(s.lastFixedDeltaTime, 0.02f);
}

TEST(Update, NotStartedBeforeTheFirstPass)
{
	// onStart is not called by addComponent: only at the beginning of a pass.
	Log log;
	Scene scene;
	scene.createNode("A").addComponent<Script>(log, "a");
	EXPECT_TRUE(log.empty());
}

TEST(Update, AllStartsRunBeforeTheFirstUpdate)
{
	Log log;
	Scene scene;
	scene.createNode("A").addComponent<Script>(log, "a");
	scene.createNode("B").addComponent<Script>(log, "b");
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "a:start", "b:start", "a:update", "b:update" }));
}

TEST(Update, DepthFirstParentsBeforeChildrenComponentsInOrder)
{
	// Root{r} -> A{a1, a2} -> A1{x}
	//         -> B{b}
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B");
	Node& a1 = scene.createNode("A1", a);
	b.addComponent<Script>(log, "b");
	a1.addComponent<Script>(log, "x");
	a.addComponent<Script>(log, "a1");
	a.addComponent<Script>(log, "a2");
	scene.root().addComponent<Script>(log, "r");
	scene.update(0.0f);
	log.erase(log.begin(), log.begin() + 5);	// the starts
	EXPECT_EQ(log, (Log{ "r:update", "a1:update", "a2:update", "x:update", "b:update" }));
}

TEST(Update, StartsFollowTheSameOrder)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B");
	Node& a1 = scene.createNode("A1", a);
	b.addComponent<Script>(log, "b");
	a1.addComponent<Script>(log, "x");
	a.addComponent<Script>(log, "a");
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "a:start", "x:start", "b:start", "a:update", "x:update", "b:update" }));
}

TEST(Update, ChildOrderFollowsSetParent)
{
	// setParent appends at the end: the moved node is updated after its new siblings.
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B");
	a.addComponent<Script>(log, "a");
	b.addComponent<Script>(log, "b");
	a.setParent(scene.root());	// already the parent: nothing changes
	scene.update(0.0f);
	log.clear();

	Node& holder = scene.createNode("H");
	a.setParent(holder);	// A is now below H, after B
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "b:update", "a:update" }));
}

// =============================================================================================
// Active state
// =============================================================================================

TEST(Update, InactiveNodesAreNeitherStartedNorUpdated)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Node& child = scene.createNode("C", a);
	a.addComponent<Script>(log, "a");
	child.addComponent<Script>(log, "c");
	a.setActive(false);
	scene.update(0.0f);
	scene.fixedUpdate(0.0f);
	EXPECT_TRUE(log.empty());

	a.setActive(true);
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "a:start", "c:start", "a:update", "c:update" }));
}

TEST(Update, StartedOnlyOnceAcrossDeactivations)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	a.addComponent<Script>(log, "a");
	scene.update(0.0f);
	a.setActive(false);
	scene.update(0.0f);
	a.setActive(true);
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "a:start", "a:update", "a:update" }));
}

TEST(Update, DeactivatedDuringThePassIsSkipped)
{
	// a, updated first, deactivates B: b is not updated in this frame.
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B");
	Script& sa = a.addComponent<Script>(log, "a");
	b.addComponent<Script>(log, "b");
	scene.update(0.0f);
	log.clear();

	sa.action = [&] { b.setActive(false); };
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "a:update" }));
}

TEST(Update, ActivatedDuringThePassStartsNextPass)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B");
	Script& sa = a.addComponent<Script>(log, "a");
	b.addComponent<Script>(log, "b");
	b.setActive(false);
	scene.update(0.0f);
	log.clear();

	sa.action = [&] { b.setActive(true); sa.action = nullptr; };
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "a:update" }));	// b activated after the start pass: not started yet
	log.clear();
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "b:start", "a:update", "b:update" }));
}

// =============================================================================================
// Changes during a pass
// =============================================================================================

TEST(Update, ComponentAddedDuringUpdateWaitsForTheNextFrame)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Script& sa = a.addComponent<Script>(log, "a");
	scene.update(0.0f);
	log.clear();

	sa.action = [&] { a.addComponent<Script>(log, "new"); sa.action = nullptr; };
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "a:update" }));
	log.clear();
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "new:start", "a:update", "new:update" }));
}

TEST(Update, NodeCreatedDuringUpdateWaitsForTheNextFrame)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Script& sa = a.addComponent<Script>(log, "a");
	scene.update(0.0f);
	log.clear();

	// A child of A, which is being updated, and a node at the end of the root's children.
	sa.action = [&] {
		scene.createNode("child", a).addComponent<Script>(log, "child");
		scene.createNode("last").addComponent<Script>(log, "last");
		sa.action = nullptr;
	};
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "a:update" }));
	log.clear();
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "child:start", "last:start", "a:update", "child:update", "last:update" }));
}

TEST(Update, ComponentAddedDuringStartWaitsForTheNextPass)
{
	class Spawner : public Component {
	public:
		Spawner(Log& log) : _log(&log) {}
		void onStart() override { node().addComponent<Script>(*_log, "spawned"); }

	private:
		Log* _log;
	};

	Log log;
	Scene scene;
	scene.createNode("A").addComponent<Spawner>(log);
	scene.update(0.0f);
	EXPECT_TRUE(log.empty());
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "spawned:start", "spawned:update" }));
}

TEST(Update, ComponentRemovedEarlierInThePassIsNotUpdated)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Script& s1 = a.addComponent<Script>(log, "s1");
	Script& s2 = a.addComponent<Script>(log, "s2");
	scene.update(0.0f);
	log.clear();

	s1.action = [&] { a.removeComponent(s2); };
	scene.update(0.0f);
	// Removed during the pass, deleted by the flush at the end of the same frame.
	EXPECT_EQ(log, (Log{ "s1:update", "s2:destroy" }));
	EXPECT_EQ(a.componentCount(), 1u);
}

TEST(Update, ComponentRemovingItselfFinishesItsUpdate)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Script& s = a.addComponent<Script>(log, "s");
	scene.createNode("B").addComponent<Script>(log, "b");
	scene.update(0.0f);
	log.clear();

	s.action = [&] { a.removeComponent(s); };
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "s:update", "b:update", "s:destroy" }));
}

TEST(Update, NodeDestroyedEarlierInThePassIsNotUpdated)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B");
	Node& bChild = scene.createNode("BC", b);
	Script& sa = a.addComponent<Script>(log, "a");
	b.addComponent<Script>(log, "b");
	bChild.addComponent<Script>(log, "bc");
	const auto handle = b.handle();
	scene.update(0.0f);
	log.clear();

	sa.action = [&] { scene.destroy(b); };
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "a:update", "bc:destroy", "b:destroy" }));
	EXPECT_FALSE(scene.isValid(handle));
	EXPECT_TRUE(scene.validate());
}

TEST(Update, NodeDestroyingItselfIsFlushedAtTheEndOfTheFrame)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Script& sa = a.addComponent<Script>(log, "a");
	scene.createNode("B").addComponent<Script>(log, "b");
	const auto handle = a.handle();
	scene.update(0.0f);
	log.clear();

	sa.action = [&] { scene.destroy(a); };
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "a:update", "b:update", "a:destroy" }));
	EXPECT_FALSE(scene.isValid(handle));
}

TEST(Update, DestroyBeforeTheFrameIsFlushedByIt)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	a.addComponent<Script>(log, "a");
	const auto handle = a.handle();
	scene.destroy(a);
	scene.update(0.0f);
	EXPECT_EQ(log, (Log{ "a:destroy" }));	// pending: neither started nor updated
	EXPECT_FALSE(scene.isValid(handle));
}

TEST(Update, ManyNodesCreatedDuringAPass)
{
	// Enough creations to reallocate the scene's storage and the children vectors while they
	// are being walked.
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Script& sa = a.addComponent<Script>(log, "a");
	sa.action = [&] {
		for (int i = 0; i < 200; ++i) {
			scene.createNode("n", a);
			scene.createNode("m");
		}
		sa.action = nullptr;
	};
	scene.update(0.0f);
	EXPECT_EQ(scene.nodeCount(), 402u);
	EXPECT_TRUE(scene.validate());
	EXPECT_EQ(sa.updates, 1);
}

// =============================================================================================
// fixedUpdate
// =============================================================================================

TEST(Update, FixedUpdateStartsAndCallsFixedUpdateOnly)
{
	Log log;
	Scene scene;
	scene.createNode("A").addComponent<Script>(log, "a");
	scene.fixedUpdate(0.02f);
	scene.fixedUpdate(0.02f);
	EXPECT_EQ(log, (Log{ "a:start", "a:fixed", "a:fixed" }));
}

TEST(Update, StartedOnceAcrossFixedUpdateAndUpdate)
{
	Log log;
	Scene scene;
	scene.createNode("A").addComponent<Script>(log, "a");
	scene.fixedUpdate(0.02f);
	scene.update(0.016f);
	scene.fixedUpdate(0.02f);
	EXPECT_EQ(log, (Log{ "a:start", "a:fixed", "a:update", "a:fixed" }));
}

TEST(Update, FixedUpdateFollowsTheSameOrder)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B");
	scene.createNode("A1", a).addComponent<Script>(log, "x");
	b.addComponent<Script>(log, "b");
	a.addComponent<Script>(log, "a");
	scene.fixedUpdate(0.02f);
	log.erase(log.begin(), log.begin() + 3);
	EXPECT_EQ(log, (Log{ "a:fixed", "x:fixed", "b:fixed" }));
}

TEST(Update, FixedUpdateFlushesDestruction)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Script& sa = a.addComponent<Script>(log, "a");
	const auto handle = a.handle();
	sa.action = [&] { scene.destroy(a); };
	scene.fixedUpdate(0.02f);
	EXPECT_EQ(log, (Log{ "a:start", "a:fixed", "a:destroy" }));
	EXPECT_FALSE(scene.isValid(handle));
}

// =============================================================================================
// updateTransforms and changedTransforms
// =============================================================================================

TEST(Update, NothingChangedAtFirst)
{
	Scene scene;
	EXPECT_TRUE(scene.changedTransforms().empty());
	scene.updateTransforms();
	EXPECT_TRUE(scene.changedTransforms().empty());
}

TEST(Update, NewTransformsAreReported)
{
	Scene scene;
	Transform& a = scene.createNode("A").addComponent<Transform>();
	Transform& b = scene.createNode("B").addComponent<Transform>();
	scene.updateTransforms();
	EXPECT_EQ(scene.changedTransforms().size(), 2u);
	EXPECT_TRUE(contains(scene.changedTransforms(), &a));
	EXPECT_TRUE(contains(scene.changedTransforms(), &b));
	EXPECT_FALSE(a.isDirty());
	EXPECT_FALSE(b.isDirty());
}

TEST(Update, OnlyTheChangedOnesAreReported)
{
	Scene scene;
	Transform& a = scene.createNode("A").addComponent<Transform>();
	Transform& b = scene.createNode("B").addComponent<Transform>();
	scene.updateTransforms();

	b.setPosition(Vec3(1, 0, 0));
	scene.updateTransforms();
	EXPECT_EQ(scene.changedTransforms(), (std::vector<Transform*>{ &b }));
	EXPECT_FALSE(contains(scene.changedTransforms(), &a));

	scene.updateTransforms();
	EXPECT_TRUE(scene.changedTransforms().empty());	// nothing since
}

TEST(Update, ADescendantMovesWithItsParent)
{
	Scene scene;
	Node& p = scene.createNode("P");
	Node& c = scene.createNode("C", p);
	Node& g = scene.createNode("G", c);
	Node& other = scene.createNode("O");
	Transform& tp = p.addComponent<Transform>();
	Transform& tc = c.addComponent<Transform>();
	Transform& tg = g.addComponent<Transform>();
	other.addComponent<Transform>();
	scene.updateTransforms();

	tp.setPosition(Vec3(0, 1, 0));
	scene.updateTransforms();
	const std::vector<Transform*>& changed = scene.changedTransforms();
	ASSERT_EQ(changed.size(), 3u);
	// Parents before children.
	EXPECT_LT(indexOf(changed, &tp), indexOf(changed, &tc));
	EXPECT_LT(indexOf(changed, &tc), indexOf(changed, &tg));
	EXPECT_TRUE(tg.worldPosition().nearlyEqual(Vec3(0, 1, 0)));
}

TEST(Update, TheChainStopsTheReport)
{
	// P (Transform) -> F (none) -> C (Transform): C does not move with P.
	Scene scene;
	Node& p = scene.createNode("P");
	Node& f = scene.createNode("F", p);
	Node& c = scene.createNode("C", f);
	Transform& tp = p.addComponent<Transform>();
	Transform& tc = c.addComponent<Transform>();
	scene.updateTransforms();

	tp.setPosition(Vec3(1, 0, 0));
	scene.updateTransforms();
	EXPECT_EQ(scene.changedTransforms(), (std::vector<Transform*>{ &tp }));
	EXPECT_FALSE(contains(scene.changedTransforms(), &tc));
}

TEST(Update, ChangedThenReadDuringTheFrameIsStillReported)
{
	// worldMatrix() cleans the dirty flag, but the transform did move since the last report.
	Scene scene;
	Node& p = scene.createNode("P");
	Node& c = scene.createNode("C", p);
	Transform& tp = p.addComponent<Transform>();
	Transform& tc = c.addComponent<Transform>();
	scene.updateTransforms();

	tp.setPosition(Vec3(2, 0, 0));
	(void)tc.worldMatrix();	// cleans both
	EXPECT_FALSE(tp.isDirty());
	scene.updateTransforms();
	EXPECT_TRUE(contains(scene.changedTransforms(), &tp));
	EXPECT_TRUE(contains(scene.changedTransforms(), &tc));
}

TEST(Update, ReparentedTransformIsReported)
{
	Scene scene;
	Node& p = scene.createNode("P");
	Node& x = scene.createNode("x");
	p.addComponent<Transform>(Vec3(5, 0, 0));
	Transform& tx = x.addComponent<Transform>();
	scene.updateTransforms();

	x.setParent(p, false);
	scene.updateTransforms();
	EXPECT_EQ(scene.changedTransforms(), (std::vector<Transform*>{ &tx }));
}

TEST(Update, TransformsOfInactiveNodesAreUpdatedToo)
{
	// ADR-0012, section 8: inactive nodes are not updated, their transforms keep working.
	Scene scene;
	Node& a = scene.createNode("A");
	Transform& t = a.addComponent<Transform>();
	a.setActive(false);
	scene.updateTransforms();
	t.setPosition(Vec3(1, 0, 0));
	scene.updateTransforms();
	EXPECT_EQ(scene.changedTransforms(), (std::vector<Transform*>{ &t }));
	EXPECT_FALSE(t.isDirty());
}

TEST(Update, PendingDestroyTransformsAreNotReported)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B");
	Transform& ta = a.addComponent<Transform>();
	Transform& tb = b.addComponent<Transform>();
	scene.updateTransforms();

	ta.setPosition(Vec3(1, 0, 0));
	tb.setPosition(Vec3(1, 0, 0));
	scene.destroy(a);
	b.removeComponent(tb);
	scene.updateTransforms();
	EXPECT_TRUE(scene.changedTransforms().empty());
}

TEST(Update, UpdateReportsWhatComponentsMoved)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& still = scene.createNode("Still");
	a.addComponent<Mover>();
	Transform& tStill = still.addComponent<Transform>();
	scene.update(0.5f);	// first frame: both are new
	scene.update(0.5f);
	EXPECT_EQ(scene.changedTransforms(), (std::vector<Transform*>{ a.transform() }));
	EXPECT_FALSE(contains(scene.changedTransforms(), &tStill));
	EXPECT_FALSE(a.transform()->isDirty());
	EXPECT_TRUE(a.transform()->position().nearlyEqual(Vec3(1, 0, 0)));
}

TEST(Update, FixedUpdateReportsTooAndTheListIsReplaced)
{
	class FixedMover : public Component {
	public:
		using Requires = std::tuple<Transform>;
		void fixedUpdate(float dt) override
		{
			Transform& t = *node().transform();
			t.setPosition(t.position() + Vec3(0, dt, 0));
		}
	};

	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B");
	a.addComponent<FixedMover>();
	b.addComponent<Mover>();
	scene.update(0.0f);

	scene.fixedUpdate(0.02f);
	EXPECT_EQ(scene.changedTransforms(), (std::vector<Transform*>{ a.transform() }));
	scene.update(0.016f);
	EXPECT_EQ(scene.changedTransforms(), (std::vector<Transform*>{ b.transform() }));
}

TEST(Update, NodeDestroyedDuringUpdateIsNotReported)
{
	Log log;
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B");
	Script& sa = a.addComponent<Script>(log, "a");
	b.addComponent<Mover>();
	scene.update(0.0f);

	sa.action = [&] { scene.destroy(b); };	// before b's Mover moves it
	scene.update(1.0f);
	EXPECT_TRUE(scene.changedTransforms().empty());
	EXPECT_TRUE(scene.validate());
}
