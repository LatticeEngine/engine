#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <tuple>
#include <vector>

#include "Math/Matrix.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "Scene/Component.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0012, step 3: Transform.
//
//   class Transform : public Component
//       Transform();  Transform(Vec3 position, Quat rotation = IDENTITY, Vec3 scale = UNIT_SCALE);
//       position() / setPosition(),  rotation() / setRotation(),  scale() / setScale()
//       localMatrix()          translation * rotation * scale
//       worldMatrix()          parentWorld * local, lazy (dirty flag)
//       worldPosition(), worldRotation(), setWorldPosition(), setWorldRotation()
//       isDirty()              the world matrix must be recomputed
//   Node::transform()          nullptr when the node has none (+ const)
//   Node::setParent(newParent, keepWorldTransform = true)
//
// The parent transform is the Transform of the DIRECT parent; without one, world = local.

namespace {
	using lattice::math::Mat4;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::scene::Component;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	constexpr float HALF_PI = std::numbers::pi_v<float> / 2.0f;

	// The local matrix written out, independently of Transform's code.
	Mat4 explicitLocal(const Vec3& position, const Quat& rotation, const Vec3& scale)
	{
		return Mat4::translation(position) * Mat4(rotation.toRotationMatrix()) * Mat4::scaling(scale);
	}

	Mat4 explicitLocal(const Transform& t)
	{
		return explicitLocal(t.position(), t.rotation(), t.scale());
	}

	// The chain rule of ADR-0012, section 7, written out: up while the direct parent has a Transform.
	Mat4 expectedWorld(const Node& node)
	{
		const Mat4 local = explicitLocal(*node.transform());
		const Node* parent = node.parent();
		if (parent != nullptr && parent->transform() != nullptr)
			return expectedWorld(*parent) * local;
		return local;
	}

	// Element by element, with a tolerance relative to the largest element of the expected matrix.
	::testing::AssertionResult matNear(const Mat4& actual, const Mat4& expected, float tolerance = 1e-4f)
	{
		float magnitude = 1.0f;
		for (std::size_t c = 0; c < 4; ++c)
			for (std::size_t r = 0; r < 4; ++r) {
				const float e = std::fabs(expected[c][r]);
				magnitude = e > magnitude ? e : magnitude;
			}
		for (std::size_t c = 0; c < 4; ++c)
			for (std::size_t r = 0; r < 4; ++r)
				if (std::fabs(actual[c][r] - expected[c][r]) > tolerance * magnitude)
					return ::testing::AssertionFailure() << actual << "\n  expected " << expected;
		return ::testing::AssertionSuccess();
	}

	::testing::AssertionResult vecNear(const Vec3& actual, const Vec3& expected, float tolerance = 1e-4f)
	{
		const float magnitude = 1.0f + expected.length();
		if ((actual - expected).length() > tolerance * magnitude)
			return ::testing::AssertionFailure() << actual << " expected " << expected;
		return ::testing::AssertionSuccess();
	}

	::testing::AssertionResult sameRotation(const Quat& actual, const Quat& expected)
	{
		if (!actual.sameRotation(expected, 1e-4f))
			return ::testing::AssertionFailure() << actual << " expected " << expected;
		return ::testing::AssertionSuccess();
	}

	class Random {
	public:
		explicit Random(std::uint32_t seed) : state(seed) {}
		std::uint32_t next()
		{
			state = state * 1664525u + 1013904223u;
			return state >> 8;
		}
		std::size_t below(std::size_t n) { return static_cast<std::size_t>(next()) % n; }
		float uniform(float lo, float hi) { return lo + (hi - lo) * static_cast<float>(next() & 0xFFFF) / 65535.0f; }
		Vec3 vec(float lo, float hi) { return Vec3(uniform(lo, hi), uniform(lo, hi), uniform(lo, hi)); }
		Quat rotation()
		{
			return Quat::fromAxisAngle(vec(-1.0f, 1.0f).safeNormalisedCopy(Vec3::UNIT_Y), uniform(-3.0f, 3.0f));
		}

	private:
		std::uint32_t state;
	};

	// Requires a Transform, as a MeshComponent would.
	class NeedsTransform : public Component {
	public:
		using Requires = std::tuple<Transform>;
	};
}

// =============================================================================================
// The component
// =============================================================================================

TEST(Transform, DefaultIsTheIdentity)
{
	Scene scene;
	Transform& t = scene.createNode("A").addComponent<Transform>();
	EXPECT_TRUE(t.position().nearlyEqual(Vec3::ZERO));
	EXPECT_TRUE(t.rotation().nearlyEqual(Quat::IDENTITY));
	EXPECT_TRUE(t.scale().nearlyEqual(Vec3::UNIT_SCALE));
	EXPECT_TRUE(matNear(t.localMatrix(), Mat4::IDENTITY));
	EXPECT_TRUE(matNear(t.worldMatrix(), Mat4::IDENTITY));
}

TEST(Transform, ConstructorSetsTheLocalValues)
{
	Scene scene;
	const Quat q = Quat::fromAxisAngle(Vec3::UNIT_Z, 0.5f);
	Transform& t = scene.createNode("A").addComponent<Transform>(Vec3(1, 2, 3), q, Vec3(2, 2, 2));
	EXPECT_TRUE(t.position().nearlyEqual(Vec3(1, 2, 3)));
	EXPECT_TRUE(t.rotation().nearlyEqual(q));
	EXPECT_TRUE(t.scale().nearlyEqual(Vec3(2, 2, 2)));

	Transform& onlyPosition = scene.createNode("B").addComponent<Transform>(Vec3(4, 5, 6));
	EXPECT_TRUE(onlyPosition.rotation().nearlyEqual(Quat::IDENTITY));
	EXPECT_TRUE(onlyPosition.scale().nearlyEqual(Vec3::UNIT_SCALE));
}

TEST(Transform, SettersAndGetters)
{
	Scene scene;
	Transform& t = scene.createNode("A").addComponent<Transform>();
	const Quat q = Quat::fromAxisAngle(Vec3::UNIT_X, 1.0f);
	t.setPosition(Vec3(-1, 0, 7));
	t.setRotation(q);
	t.setScale(Vec3(1, 2, 3));
	EXPECT_TRUE(t.position().nearlyEqual(Vec3(-1, 0, 7)));
	EXPECT_TRUE(t.rotation().nearlyEqual(q));
	EXPECT_TRUE(t.scale().nearlyEqual(Vec3(1, 2, 3)));
}

TEST(Transform, LocalMatrixIsTranslationRotationScale)
{
	Scene scene;
	const Quat q = Quat::fromAxisAngle(Vec3(1, 1, 0).normalisedCopy(), 0.7f);
	Transform& t = scene.createNode("A").addComponent<Transform>(Vec3(3, -2, 1), q, Vec3(1, 2, 0.5f));
	EXPECT_TRUE(matNear(t.localMatrix(), explicitLocal(Vec3(3, -2, 1), q, Vec3(1, 2, 0.5f))));
	// The scale applies first, the translation last: a point at (1, 0, 0) is scaled, rotated, moved.
	EXPECT_TRUE(vecNear(t.localMatrix().transformPoint(Vec3(1, 0, 0)), Vec3(3, -2, 1) + q * Vec3(1, 0, 0)));
}

// =============================================================================================
// Node::transform()
// =============================================================================================

TEST(Transform, NodeWithoutTransform)
{
	Scene scene;
	Node& node = scene.createNode("A");
	EXPECT_EQ(node.transform(), nullptr);
	EXPECT_EQ(scene.root().transform(), nullptr);
}

TEST(Transform, NodeKeepsAPointerToItsTransform)
{
	Scene scene;
	Node& node = scene.createNode("A");
	Transform& t = node.addComponent<Transform>();
	EXPECT_EQ(node.transform(), &t);
	EXPECT_EQ(node.getComponent<Transform>(), &t);
	EXPECT_EQ(&t.node(), &node);
	const Node& constNode = node;
	EXPECT_EQ(constNode.transform(), &t);
}

TEST(Transform, RequiresTransformSetsThePointer)
{
	Scene scene;
	Node& node = scene.createNode("A");
	node.addComponent<NeedsTransform>();
	ASSERT_NE(node.transform(), nullptr);
	EXPECT_EQ(node.transform(), node.getComponent<Transform>());
}

TEST(Transform, RemovingTheTransformClearsThePointerAtTheFlush)
{
	Scene scene;
	Node& node = scene.createNode("A");
	Transform& t = node.addComponent<Transform>();
	node.removeComponent(t);
	EXPECT_EQ(node.transform(), &t);	// deferred, like every removal
	scene.flushDestroyed();
	EXPECT_EQ(node.transform(), nullptr);
	EXPECT_TRUE(scene.validate());

	Transform& again = node.addComponent<Transform>();	// a new one is allowed once the old one is gone
	EXPECT_EQ(node.transform(), &again);
}

// =============================================================================================
// World transform and the chain rule
// =============================================================================================

TEST(Transform, UnderTheRootWorldIsLocal)
{
	// The root has no Transform: the chain stops there.
	Scene scene;
	const Quat q = Quat::fromAxisAngle(Vec3::UNIT_Y, 0.3f);
	Transform& t = scene.createNode("A").addComponent<Transform>(Vec3(1, 2, 3), q, Vec3(2, 1, 1));
	EXPECT_TRUE(matNear(t.worldMatrix(), t.localMatrix()));
	EXPECT_TRUE(vecNear(t.worldPosition(), Vec3(1, 2, 3)));
	EXPECT_TRUE(sameRotation(t.worldRotation(), q));
}

TEST(Transform, ChildOfATransformedParent)
{
	// Parent at (10, 0, 0), a quarter turn about Y, scale 2. Child at (1, 0, 0) in the parent:
	// scaled to (2, 0, 0), rotated to (0, 0, -2), moved to (10, 0, -2).
	Scene scene;
	Node& parent = scene.createNode("P");
	Node& child = scene.createNode("C", parent);
	const Quat quarter = Quat::fromAxisAngle(Vec3::UNIT_Y, HALF_PI);
	Transform& p = parent.addComponent<Transform>(Vec3(10, 0, 0), quarter, Vec3(2, 2, 2));
	Transform& c = child.addComponent<Transform>(Vec3(1, 0, 0));

	EXPECT_TRUE(vecNear(c.worldPosition(), Vec3(10, 0, -2)));
	EXPECT_TRUE(matNear(c.worldMatrix(), p.worldMatrix() * c.localMatrix()));
	EXPECT_TRUE(sameRotation(c.worldRotation(), quarter));
}

TEST(Transform, WorldRotationComposes)
{
	Scene scene;
	Node& parent = scene.createNode("P");
	Node& child = scene.createNode("C", parent);
	const Quat a = Quat::fromAxisAngle(Vec3::UNIT_X, 0.4f);
	const Quat b = Quat::fromAxisAngle(Vec3::UNIT_Z, 1.1f);
	parent.addComponent<Transform>(Vec3(1, 1, 1), a);
	Transform& c = child.addComponent<Transform>(Vec3::ZERO, b);
	EXPECT_TRUE(sameRotation(c.worldRotation(), a * b));
}

TEST(Transform, ChainOfThree)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	Node& c = scene.createNode("C", b);
	a.addComponent<Transform>(Vec3(1, 0, 0), Quat::fromAxisAngle(Vec3::UNIT_Z, 0.5f), Vec3(2, 2, 2));
	b.addComponent<Transform>(Vec3(0, 3, 0), Quat::fromAxisAngle(Vec3::UNIT_X, -0.2f));
	Transform& tc = c.addComponent<Transform>(Vec3(0, 0, 4), Quat::IDENTITY, Vec3(1, 3, 1));
	EXPECT_TRUE(matNear(tc.worldMatrix(), expectedWorld(c)));
}

TEST(Transform, ChainStopsAtAParentWithoutTransform)
{
	// A (Transform) -> B (none: a folder) -> C (Transform): C's world is its local.
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	Node& c = scene.createNode("C", b);
	a.addComponent<Transform>(Vec3(100, 0, 0));
	Transform& tc = c.addComponent<Transform>(Vec3(1, 2, 3));
	EXPECT_TRUE(matNear(tc.worldMatrix(), tc.localMatrix()));
	EXPECT_TRUE(vecNear(tc.worldPosition(), Vec3(1, 2, 3)));
}

TEST(Transform, NonUniformScaleUnderARotationIsStillExact)
{
	// The world matrix is sheared, but it is still the exact product (ADR-0012, section 7).
	Scene scene;
	Node& parent = scene.createNode("P");
	Node& child = scene.createNode("C", parent);
	parent.addComponent<Transform>(Vec3::ZERO, Quat::IDENTITY, Vec3(1, 4, 1));
	Transform& c = child.addComponent<Transform>(Vec3(0, 1, 0), Quat::fromAxisAngle(Vec3::UNIT_Z, 0.8f));
	EXPECT_TRUE(matNear(c.worldMatrix(), expectedWorld(child)));
	EXPECT_TRUE(vecNear(c.worldPosition(), Vec3(0, 4, 0)));
}

// =============================================================================================
// Dirty flags
// =============================================================================================

TEST(Transform, NewTransformIsDirtyUntilRead)
{
	Scene scene;
	Transform& t = scene.createNode("A").addComponent<Transform>();
	EXPECT_TRUE(t.isDirty());
	(void)t.worldMatrix();
	EXPECT_FALSE(t.isDirty());
}

TEST(Transform, EachSetterMarksDirty)
{
	Scene scene;
	Transform& t = scene.createNode("A").addComponent<Transform>();

	(void)t.worldMatrix();
	t.setPosition(Vec3(1, 0, 0));
	EXPECT_TRUE(t.isDirty());

	(void)t.worldMatrix();
	t.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, 1.0f));
	EXPECT_TRUE(t.isDirty());

	(void)t.worldMatrix();
	t.setScale(Vec3(2, 2, 2));
	EXPECT_TRUE(t.isDirty());
}

TEST(Transform, ChangingAParentMarksItsDescendants)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	Node& c = scene.createNode("C", b);
	Node& other = scene.createNode("Other");
	Transform& ta = a.addComponent<Transform>();
	Transform& tb = b.addComponent<Transform>();
	Transform& tc = c.addComponent<Transform>();
	Transform& tOther = other.addComponent<Transform>();
	(void)tc.worldMatrix();
	(void)tOther.worldMatrix();

	ta.setPosition(Vec3(5, 0, 0));
	EXPECT_TRUE(ta.isDirty());
	EXPECT_TRUE(tb.isDirty());
	EXPECT_TRUE(tc.isDirty());
	EXPECT_FALSE(tOther.isDirty());	// not below A
}

TEST(Transform, ChangingAChildDoesNotMarkItsParent)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	Transform& ta = a.addComponent<Transform>();
	Transform& tb = b.addComponent<Transform>();
	(void)tb.worldMatrix();
	tb.setPosition(Vec3(1, 0, 0));
	EXPECT_FALSE(ta.isDirty());
	EXPECT_TRUE(tb.isDirty());
}

TEST(Transform, MarkingStopsWhereTheChainStops)
{
	// A (Transform) -> B (none) -> C (Transform): C does not depend on A.
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	Node& c = scene.createNode("C", b);
	Transform& ta = a.addComponent<Transform>();
	Transform& tc = c.addComponent<Transform>();
	(void)ta.worldMatrix();
	(void)tc.worldMatrix();
	ta.setPosition(Vec3(1, 0, 0));
	EXPECT_FALSE(tc.isDirty());
}

TEST(Transform, ReadingAChildRecomputesItsParents)
{
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	Transform& ta = a.addComponent<Transform>();
	Transform& tb = b.addComponent<Transform>();
	ta.setPosition(Vec3(3, 0, 0));
	(void)tb.worldMatrix();
	EXPECT_FALSE(ta.isDirty());
	EXPECT_FALSE(tb.isDirty());
}

TEST(Transform, WorldFollowsALaterChangeOfAnAncestor)
{
	// Read, change the grandparent, read again: the lazy cache must not return the old value.
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	Node& c = scene.createNode("C", b);
	Transform& ta = a.addComponent<Transform>();
	b.addComponent<Transform>(Vec3(0, 1, 0));
	Transform& tc = c.addComponent<Transform>(Vec3(0, 0, 1));
	EXPECT_TRUE(vecNear(tc.worldPosition(), Vec3(0, 1, 1)));

	ta.setPosition(Vec3(10, 0, 0));
	EXPECT_TRUE(vecNear(tc.worldPosition(), Vec3(10, 1, 1)));
	ta.setScale(Vec3(2, 2, 2));
	EXPECT_TRUE(vecNear(tc.worldPosition(), Vec3(10, 2, 2)));
	ta.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, 0.6f));
	EXPECT_TRUE(matNear(tc.worldMatrix(), expectedWorld(c)));
}

TEST(Transform, SettingTheSameParentTwiceInARow)
{
	// The second change happens while the child is already dirty: it must still be seen.
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	Transform& ta = a.addComponent<Transform>();
	Transform& tb = b.addComponent<Transform>(Vec3(1, 0, 0));
	(void)tb.worldMatrix();
	ta.setPosition(Vec3(1, 0, 0));
	ta.setPosition(Vec3(2, 0, 0));
	EXPECT_TRUE(vecNear(tb.worldPosition(), Vec3(3, 0, 0)));
}

// =============================================================================================
// Adding and removing a Transform in a chain
// =============================================================================================

TEST(Transform, AddingAParentTransformMovesTheChild)
{
	Scene scene;
	Node& parent = scene.createNode("P");
	Node& child = scene.createNode("C", parent);
	Transform& c = child.addComponent<Transform>(Vec3(1, 0, 0));
	EXPECT_TRUE(vecNear(c.worldPosition(), Vec3(1, 0, 0)));

	parent.addComponent<Transform>(Vec3(0, 5, 0));
	EXPECT_TRUE(c.isDirty());
	EXPECT_TRUE(vecNear(c.worldPosition(), Vec3(1, 5, 0)));
}

TEST(Transform, AddingATransformInTheMiddleLinksTheChain)
{
	// A (Transform) -> B (none) -> C (Transform); B gets one: C now depends on A through B.
	Scene scene;
	Node& a = scene.createNode("A");
	Node& b = scene.createNode("B", a);
	Node& c = scene.createNode("C", b);
	a.addComponent<Transform>(Vec3(100, 0, 0));
	Transform& tc = c.addComponent<Transform>(Vec3(1, 0, 0));
	EXPECT_TRUE(vecNear(tc.worldPosition(), Vec3(1, 0, 0)));
	b.addComponent<Transform>(Vec3(0, 10, 0));
	EXPECT_TRUE(vecNear(tc.worldPosition(), Vec3(101, 10, 0)));
}

TEST(Transform, RemovingAParentTransformCutsTheChain)
{
	Scene scene;
	Node& parent = scene.createNode("P");
	Node& child = scene.createNode("C", parent);
	Transform& p = parent.addComponent<Transform>(Vec3(0, 5, 0));
	Transform& c = child.addComponent<Transform>(Vec3(1, 0, 0));
	EXPECT_TRUE(vecNear(c.worldPosition(), Vec3(1, 5, 0)));

	parent.removeComponent(p);
	scene.flushDestroyed();
	EXPECT_TRUE(vecNear(c.worldPosition(), Vec3(1, 0, 0)));
}

TEST(Transform, DestroyingAParentWithATransformKeepsTheSceneValid)
{
	Scene scene;
	Node& parent = scene.createNode("P");
	Node& child = scene.createNode("C", parent);
	parent.addComponent<Transform>(Vec3(0, 5, 0));
	child.addComponent<Transform>(Vec3(1, 0, 0));
	scene.destroy(parent);
	scene.flushDestroyed();
	EXPECT_EQ(scene.nodeCount(), 1u);
	EXPECT_TRUE(scene.validate());
}

// =============================================================================================
// setParent and keepWorldTransform
// =============================================================================================

TEST(Transform, SetParentWithoutKeepingTheWorldKeepsTheLocal)
{
	Scene scene;
	Node& p = scene.createNode("P");
	Node& x = scene.createNode("x");
	p.addComponent<Transform>(Vec3(10, 0, 0), Quat::fromAxisAngle(Vec3::UNIT_Z, 0.5f));
	Transform& tx = x.addComponent<Transform>(Vec3(1, 2, 3));
	(void)tx.worldMatrix();

	x.setParent(p, false);
	EXPECT_TRUE(tx.position().nearlyEqual(Vec3(1, 2, 3)));
	EXPECT_TRUE(tx.isDirty());
	EXPECT_TRUE(matNear(tx.worldMatrix(), expectedWorld(x)));
}

TEST(Transform, SetParentKeepsTheWorldByDefault)
{
	Scene scene;
	Node& p = scene.createNode("P");
	Node& x = scene.createNode("x");
	const Quat q = Quat::fromAxisAngle(Vec3(0, 1, 1).normalisedCopy(), 0.9f);
	p.addComponent<Transform>(Vec3(10, -3, 2), Quat::fromAxisAngle(Vec3::UNIT_Y, 1.2f), Vec3(2, 2, 2));
	Transform& tx = x.addComponent<Transform>(Vec3(1, 2, 3), q, Vec3(3, 3, 3));
	const Mat4 before = tx.worldMatrix();

	x.setParent(p);
	EXPECT_TRUE(matNear(tx.worldMatrix(), before));
	EXPECT_TRUE(vecNear(tx.worldPosition(), Vec3(1, 2, 3)));
	EXPECT_TRUE(sameRotation(tx.worldRotation(), q));
	EXPECT_TRUE(vecNear(tx.scale(), Vec3(1.5f, 1.5f, 1.5f)));	// 3 in the world, under a scale of 2
}

TEST(Transform, SetParentKeepsTheWorldWhenLeavingATransform)
{
	Scene scene;
	Node& p = scene.createNode("P");
	Node& x = scene.createNode("x", p);
	p.addComponent<Transform>(Vec3(10, 0, 0), Quat::fromAxisAngle(Vec3::UNIT_X, 0.7f));
	Transform& tx = x.addComponent<Transform>(Vec3(0, 1, 0));
	const Mat4 before = tx.worldMatrix();

	x.setParent(scene.root());	// no Transform: the new local is the old world
	EXPECT_TRUE(matNear(tx.localMatrix(), before));
	EXPECT_TRUE(matNear(tx.worldMatrix(), before));
}

TEST(Transform, SetParentKeepsTheWorldBetweenTwoTransforms)
{
	Scene scene;
	Node& p = scene.createNode("P");
	Node& q = scene.createNode("Q");
	Node& x = scene.createNode("x", p);
	p.addComponent<Transform>(Vec3(1, 2, 3), Quat::fromAxisAngle(Vec3::UNIT_Z, 0.3f));
	q.addComponent<Transform>(Vec3(-4, 0, 1), Quat::fromAxisAngle(Vec3::UNIT_X, -1.0f), Vec3(0.5f, 0.5f, 0.5f));
	Transform& tx = x.addComponent<Transform>(Vec3(2, 0, 0), Quat::fromAxisAngle(Vec3::UNIT_Y, 0.4f));
	const Mat4 before = tx.worldMatrix();

	x.setParent(q);
	EXPECT_TRUE(matNear(tx.worldMatrix(), before));
}

TEST(Transform, SetParentOfANodeWithoutTransform)
{
	// Nothing to keep: it only moves in the hierarchy. Its children with a Transform are not
	// linked to the new parent (the chain stops at x).
	Scene scene;
	Node& p = scene.createNode("P");
	Node& x = scene.createNode("x");
	Node& child = scene.createNode("child", x);
	p.addComponent<Transform>(Vec3(10, 0, 0));
	Transform& tc = child.addComponent<Transform>(Vec3(1, 0, 0));
	x.setParent(p);
	EXPECT_EQ(x.transform(), nullptr);
	EXPECT_TRUE(vecNear(tc.worldPosition(), Vec3(1, 0, 0)));
	EXPECT_TRUE(scene.validate());
}

TEST(Transform, SetParentMarksTheMovedSubtree)
{
	Scene scene;
	Node& p = scene.createNode("P");
	Node& x = scene.createNode("x");
	Node& y = scene.createNode("y", x);
	p.addComponent<Transform>(Vec3(0, 7, 0));
	Transform& tx = x.addComponent<Transform>();
	Transform& ty = y.addComponent<Transform>(Vec3(1, 0, 0));
	(void)ty.worldMatrix();

	x.setParent(p, false);
	EXPECT_TRUE(tx.isDirty());
	EXPECT_TRUE(ty.isDirty());
	EXPECT_TRUE(vecNear(ty.worldPosition(), Vec3(1, 7, 0)));
}

// =============================================================================================
// World setters
// =============================================================================================

TEST(Transform, SetWorldPositionWithoutParentTransform)
{
	Scene scene;
	Transform& t = scene.createNode("A").addComponent<Transform>();
	t.setWorldPosition(Vec3(4, 5, 6));
	EXPECT_TRUE(t.position().nearlyEqual(Vec3(4, 5, 6)));
}

TEST(Transform, SetWorldPositionUnderATransformedParent)
{
	Scene scene;
	Node& parent = scene.createNode("P");
	Node& child = scene.createNode("C", parent);
	parent.addComponent<Transform>(Vec3(10, 0, 0), Quat::fromAxisAngle(Vec3::UNIT_Y, HALF_PI), Vec3(2, 2, 2));
	Transform& c = child.addComponent<Transform>();

	c.setWorldPosition(Vec3(10, 0, -2));	// the example of ChildOfATransformedParent, backwards
	EXPECT_TRUE(vecNear(c.position(), Vec3(1, 0, 0)));
	EXPECT_TRUE(vecNear(c.worldPosition(), Vec3(10, 0, -2)));
}

TEST(Transform, SetWorldRotationUnderARotatedParent)
{
	Scene scene;
	Node& parent = scene.createNode("P");
	Node& child = scene.createNode("C", parent);
	const Quat a = Quat::fromAxisAngle(Vec3::UNIT_X, 0.6f);
	const Quat target = Quat::fromAxisAngle(Vec3(1, 2, 3).normalisedCopy(), 1.3f);
	parent.addComponent<Transform>(Vec3(3, 0, 0), a);
	Transform& c = child.addComponent<Transform>();

	c.setWorldRotation(target);
	EXPECT_TRUE(sameRotation(c.worldRotation(), target));
	EXPECT_TRUE(sameRotation(a * c.rotation(), target));
}

TEST(Transform, SetWorldPositionKeepsTheOtherValues)
{
	Scene scene;
	Node& parent = scene.createNode("P");
	Node& child = scene.createNode("C", parent);
	parent.addComponent<Transform>(Vec3(1, 1, 1));
	const Quat q = Quat::fromAxisAngle(Vec3::UNIT_Z, 0.2f);
	Transform& c = child.addComponent<Transform>(Vec3::ZERO, q, Vec3(2, 3, 4));
	c.setWorldPosition(Vec3(0, 0, 0));
	EXPECT_TRUE(c.rotation().nearlyEqual(q));
	EXPECT_TRUE(c.scale().nearlyEqual(Vec3(2, 3, 4)));
}

// =============================================================================================
// Random hierarchies against the explicit product
// =============================================================================================

TEST(Transform, RandomHierarchiesMatchTheExplicitProduct)
{
	// ADR-0012, section 13: random hierarchies, random changes, every world matrix compared with
	// the product of the local matrices along the chain. Reads are mixed with changes, so the
	// lazy cache is used between them.
	Random random(2026);
	for (int round = 0; round < 20; ++round) {
		Scene scene;
		std::vector<Node*> nodes;
		for (int i = 0; i < 30; ++i) {
			Node& parent = nodes.empty() || random.below(4) == 0 ? scene.root() : *nodes[random.below(nodes.size())];
			Node& node = scene.createNode("n", parent);
			if (random.below(5) != 0)	// four nodes in five have a Transform
				node.addComponent<Transform>(random.vec(-5.0f, 5.0f), random.rotation(), random.vec(0.8f, 1.25f));
			nodes.push_back(&node);
		}

		for (int step = 0; step < 100; ++step) {
			Node& node = *nodes[random.below(nodes.size())];
			Transform* t = node.transform();
			switch (random.below(6)) {
			case 0: if (t) t->setPosition(random.vec(-5.0f, 5.0f)); break;
			case 1: if (t) t->setRotation(random.rotation()); break;
			case 2: if (t) t->setScale(random.vec(0.8f, 1.25f)); break;
			case 3: {
				Node& newParent = random.below(4) == 0 ? scene.root() : *nodes[random.below(nodes.size())];
				if (&newParent != &node && !newParent.isDescendantOf(node)) {
					const bool hadWorld = t != nullptr;
					const Vec3 worldBefore = hadWorld ? t->worldPosition() : Vec3::ZERO;
					const bool keep = random.below(2) == 0;
					node.setParent(newParent, keep);
					if (hadWorld && keep)
						ASSERT_TRUE(vecNear(t->worldPosition(), worldBefore, 1e-3f)) << "round " << round << ", step " << step;
				}
				break;
			}
			case 4: if (!t) node.addComponent<Transform>(random.vec(-5.0f, 5.0f)); break;
			default: {
				// A read, to clean part of the tree between changes.
				Node& read = *nodes[random.below(nodes.size())];
				if (read.transform())
					(void)read.transform()->worldMatrix();
				break;
			}
			}

			if (step % 10 == 9)
				for (Node* n : nodes)
					if (n->transform())
						ASSERT_TRUE(matNear(n->transform()->worldMatrix(), expectedWorld(*n), 1e-3f))
							<< "round " << round << ", step " << step;
		}
		EXPECT_TRUE(scene.validate());
	}
}
