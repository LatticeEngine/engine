#include <gtest/gtest.h>

#include <cstddef>
#include <functional>
#include <numbers>

#include "Math/Matrix.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "Scene/Component.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0021, step 11: Transform::setInterpolated, resetInterpolation, renderMatrix and renderRotation,
// and Scene::fixedUpdate, which keeps the values of the previous step.

namespace {
	using lattice::math::Mat4;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::scene::Component;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	constexpr float kPi = std::numbers::pi_v<float>;
	constexpr float kStep = 0.02f;

	void expectNear(const Vec3& actual, const Vec3& expected)
	{
		EXPECT_NEAR(actual.x, expected.x, 1e-5f);
		EXPECT_NEAR(actual.y, expected.y, 1e-5f);
		EXPECT_NEAR(actual.z, expected.z, 1e-5f);
	}

	void expectSame(const Mat4& actual, const Mat4& expected)
	{
		for (std::size_t column = 0; column < 4; ++column)
			for (std::size_t row = 0; row < 4; ++row)
				EXPECT_NEAR(actual[column][row], expected[column][row], 1e-5f) << "column " << column << ", row " << row;
	}

	// Runs a function at each fixed step.
	class OnFixedStep : public Component {
	public:
		std::function<void(Transform&)> run;
		void fixedUpdate(float /*fixedDeltaTime*/) override { run(*node().transform()); }
	};

	class SceneInterpolation : public ::testing::Test {
	protected:
		// An interpolated node which moves by step at each fixed step.
		Transform& makeMoving(const Vec3& step, Node* parent = nullptr)
		{
			Node& node = parent != nullptr ? scene.createNode("moving", *parent) : scene.createNode("moving");
			Transform& transform = node.addComponent<Transform>();
			transform.setInterpolated(true);
			node.addComponent<OnFixedStep>().run = [step](Transform& self) { self.setPosition(self.position() + step); };
			return transform;
		}

		static Vec3 drawnAt(const Transform& transform, float alpha) { return transform.renderMatrix(alpha)[3].xyz(); }

		Scene scene;
	};
}

TEST_F(SceneInterpolation, IsOffByDefault)
{
	Node& node = scene.createNode("node");
	Transform& transform = node.addComponent<Transform>(Vec3(1.0f, 2.0f, 3.0f));
	EXPECT_FALSE(transform.isInterpolated());
	EXPECT_FALSE(transform.isInterpolatedInHierarchy());
	scene.fixedUpdate(kStep);
	transform.setPosition(Vec3(5.0f, 0.0f, 0.0f));
	EXPECT_EQ(transform.renderMatrix(0.0f), transform.worldMatrix());
	expectNear(drawnAt(transform, 0.3f), Vec3(5.0f, 0.0f, 0.0f));
}

TEST_F(SceneInterpolation, HalfwayBetweenTwoSteps)
{
	const Transform& transform = makeMoving(Vec3(2.0f, 0.0f, -4.0f));
	scene.fixedUpdate(kStep);
	expectNear(drawnAt(transform, 0.0f), Vec3(0.0f, 0.0f, 0.0f));
	expectNear(drawnAt(transform, 0.5f), Vec3(1.0f, 0.0f, -2.0f));
	expectNear(drawnAt(transform, 1.0f), Vec3(2.0f, 0.0f, -4.0f));
	scene.fixedUpdate(kStep);
	expectNear(drawnAt(transform, 0.0f), Vec3(2.0f, 0.0f, -4.0f));	// where the previous step ended: no jump
	expectNear(drawnAt(transform, 0.25f), Vec3(2.5f, 0.0f, -5.0f));
	expectNear(transform.worldPosition(), Vec3(4.0f, 0.0f, -8.0f));	// the real place
}

TEST_F(SceneInterpolation, AStoppedObjectReachesItsPlace)
{
	Transform& transform = makeMoving(Vec3(1.0f, 0.0f, 0.0f));
	scene.fixedUpdate(kStep);
	transform.node().getComponent<OnFixedStep>()->run = [](Transform&) {};
	scene.fixedUpdate(kStep);
	expectNear(drawnAt(transform, 0.0f), Vec3(1.0f, 0.0f, 0.0f));
	scene.update(0.005f);	// a frame without a step changes nothing
	expectNear(drawnAt(transform, 0.7f), Vec3(1.0f, 0.0f, 0.0f));
}

TEST_F(SceneInterpolation, AnObjectAtRestKeepsTheSameMatrixToTheLastBit)
{
	// The shadows that do not change are kept (ADR-0024, section 7): blending two equal rotations would round differently.
	Transform& transform = scene.createNode("still").addComponent<Transform>(Vec3(0.1f, 0.2f, 0.3f));
	transform.setRotation(Quat::fromEuler(0.3f, 1.1f, 0.7f));
	transform.setInterpolated(true);
	for (int i = 0; i < 3; ++i)
		scene.fixedUpdate(0.02f);
	for (int i = 0; i <= 100; ++i) {
		const float alpha = static_cast<float>(i) / 100.0f;
		EXPECT_EQ(transform.renderMatrix(alpha), transform.renderMatrix(0.0f));
		EXPECT_EQ(transform.renderRotation(alpha), transform.renderRotation(0.0f));
	}
}

TEST_F(SceneInterpolation, RotationsTakeTheShortestWayAndKeepTheSize)
{
	Transform& transform = makeMoving(Vec3(0.0f, 0.0f, 0.0f));
	transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, 0.75f * kPi));
	transform.node().getComponent<OnFixedStep>()->run = [](Transform& self) {
		self.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, -0.75f * kPi));	// a quarter turn further, through pi
		self.setScale(Vec3(3.0f, 1.0f, 1.0f));
	};
	scene.fixedUpdate(kStep);
	const Mat4 half = transform.renderMatrix(0.5f);
	expectNear(half.transformDirection(Vec3::UNIT_X), Vec3(-2.0f, 0.0f, 0.0f));	// half a turn, halfway between 1 and 3
	expectNear(half.transformDirection(Vec3::UNIT_Z), Vec3(0.0f, 0.0f, -1.0f));
	expectNear(transform.renderRotation(0.5f).toRotationMatrix()[0], -Vec3::UNIT_X);	// without the scale
}

TEST_F(SceneInterpolation, AChildFollowsItsParent)
{
	Transform& parent = makeMoving(Vec3(2.0f, 0.0f, 0.0f));
	Node& childNode = scene.createNode("child", parent.node());
	const Transform& child = childNode.addComponent<Transform>(Vec3(0.0f, 1.0f, 0.0f));
	Transform& moving = makeMoving(Vec3(0.0f, 0.0f, 1.0f), &childNode);
	EXPECT_FALSE(child.isInterpolated());
	EXPECT_TRUE(child.isInterpolatedInHierarchy());
	scene.fixedUpdate(kStep);
	expectNear(drawnAt(child, 0.5f), Vec3(1.0f, 1.0f, 0.0f));
	expectNear(drawnAt(moving, 0.5f), Vec3(1.0f, 1.0f, 0.5f));	// both moves
	expectSame(moving.renderMatrix(1.0f), moving.worldMatrix());

	// A node without a Transform ends the chain, as for worldMatrix().
	Node& gap = scene.createNode("gap", parent.node());
	EXPECT_FALSE(scene.createNode("below", gap).addComponent<Transform>().isInterpolatedInHierarchy());
}

TEST_F(SceneInterpolation, ATeleportDoesNotSlide)
{
	Transform& transform = makeMoving(Vec3(1.0f, 0.0f, 0.0f));
	int step = 0;
	bool resetFirst = true;
	transform.node().getComponent<OnFixedStep>()->run = [&](Transform& self) {
		if (++step % 2 == 0) {
			self.setPosition(self.position() + Vec3(1.0f, 0.0f, 0.0f));
			return;
		}
		if (resetFirst)
			self.resetInterpolation();
		self.setPosition(Vec3(100.0f, 0.0f, 0.0f));
		if (!resetFirst)
			self.resetInterpolation();
	};
	for (const bool first : { true, false }) {	// before or after the move
		resetFirst = first;
		scene.fixedUpdate(kStep);
		expectNear(drawnAt(transform, 0.0f), Vec3(100.0f, 0.0f, 0.0f));
		scene.fixedUpdate(kStep);	// and it starts again
		expectNear(drawnAt(transform, 0.5f), Vec3(100.5f, 0.0f, 0.0f));
	}
}

TEST_F(SceneInterpolation, ANewObjectAppearsAtItsPlace)
{
	// Made during a step, and placed after the setting: it does not come from the origin.
	Transform* made = nullptr;
	Transform& maker = makeMoving(Vec3(0.0f, 0.0f, 0.0f));
	maker.node().getComponent<OnFixedStep>()->run = [&](Transform&) {
		if (made != nullptr)
			return;
		made = &scene.createNode("bullet").addComponent<Transform>();
		made->setInterpolated(true);
		made->setPosition(Vec3(7.0f, 0.0f, 0.0f));
	};
	scene.fixedUpdate(kStep);
	ASSERT_NE(made, nullptr);
	expectNear(drawnAt(*made, 0.0f), Vec3(7.0f, 0.0f, 0.0f));
}

TEST_F(SceneInterpolation, AnotherParentDoesNotMakeItJump)
{
	Node& vehicle = scene.createNode("vehicle");
	vehicle.addComponent<Transform>(Vec3(50.0f, 0.0f, 0.0f));
	Transform& transform = makeMoving(Vec3(1.0f, 0.0f, 0.0f));
	scene.fixedUpdate(kStep);
	transform.node().setParent(vehicle);
	expectNear(transform.position(), Vec3(-49.0f, 0.0f, 0.0f));
	for (const float alpha : { 0.0f, 0.5f, 1.0f })
		expectNear(drawnAt(transform, alpha), Vec3(1.0f, 0.0f, 0.0f));
}

TEST_F(SceneInterpolation, AnInactiveObjectDoesNotSlideWhenItComesBack)
{
	Transform& transform = makeMoving(Vec3(1.0f, 0.0f, 0.0f));
	scene.fixedUpdate(kStep);
	transform.node().setActive(false);
	transform.setPosition(Vec3(30.0f, 0.0f, 0.0f));
	scene.fixedUpdate(kStep);
	transform.node().setActive(true);
	expectNear(drawnAt(transform, 0.0f), Vec3(30.0f, 0.0f, 0.0f));
}

TEST_F(SceneInterpolation, TurnedOffItIsDrawnWhereItIs)
{
	Transform& transform = makeMoving(Vec3(1.0f, 0.0f, 0.0f));
	scene.fixedUpdate(kStep);
	transform.setInterpolated(false);
	expectNear(drawnAt(transform, 0.0f), Vec3(1.0f, 0.0f, 0.0f));
	transform.setInterpolated(true);	// the old values are not used again
	expectNear(drawnAt(transform, 0.0f), Vec3(1.0f, 0.0f, 0.0f));
}
