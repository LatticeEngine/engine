#include <gtest/gtest.h>

#include <cmath>
#include <optional>
#include <variant>

#include "EditorCamera.h"
#include "Handles.h"
#include "Math/MathsGeneral.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "Renderer/Camera.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"
#include "UI/DrawList.h"
#include "ViewportView.h"

// ADR-0029, step 12: from the pixels to the world, and the handles. No window needed.

namespace {
	using lattice::editor::HandleMode;
	using lattice::editor::Handles;
	using lattice::editor::ViewportView;
	using lattice::math::Quat;
	using lattice::math::toRadians;
	using lattice::math::Vec2;
	using lattice::math::Vec3;
	using lattice::scene::Transform;
	using Part = Handles::Part;

	void expectNear(const Vec3& actual, const Vec3& expected, float epsilon)
	{
		EXPECT_LT(actual.distance(expected), epsilon) << actual << " instead of " << expected;
	}

	// A camera 5 metres behind the origin, that looks at it, in an image of 800 x 600 at (100, 50).
	class EditorHandles : public testing::Test {
	protected:
		void SetUp() override
		{
			lattice::scene::Node& node = scene.createNode("camera");
			node.addComponent<Transform>(Vec3(0.0f, 0.0f, -5.0f));
			camera = &node.addComponent<lattice::renderer::Camera>();
			camera->setFieldOfView(toRadians(90.0f));
			parent = &scene.createNode("parent").addComponent<Transform>();
			moved = &scene.createNode("moved", parent->node()).addComponent<Transform>();
		}
		[[nodiscard]] ViewportView view() const { return ViewportView(*camera, { 100.0f, 50.0f, 800.0f, 600.0f }); }

		// Drags a handle by this many pixels. What the component is asked to become.
		template<typename T>
		T drag(Part part, const Vec2& pixels)
		{
			handles.place(moved, view());
			const std::optional<Vec2> grip = handles.grip(part);
			EXPECT_TRUE(grip.has_value());
			EXPECT_EQ(handles.partAt(*grip), part);
			EXPECT_TRUE(handles.press(*grip));
			const T value = std::get<T>(handles.drag(*grip + pixels));
			handles.release();
			return value;
		}

		lattice::scene::Scene scene;
		lattice::renderer::Camera* camera = nullptr;
		Transform* parent = nullptr;
		Transform* moved = nullptr;
		Handles handles;
	};
}

TEST_F(EditorHandles, APointGoesToItsPixelAndBack)
{
	const std::optional<Vec2> middle = view().toScreen(Vec3(0.0f, 0.0f, 0.0f));
	ASSERT_TRUE(middle.has_value());
	EXPECT_LT(middle->distance({ 500.0f, 350.0f }), 1e-2f);
	const Vec3 point(1.0f, 2.0f, 3.0f);
	const std::optional<Vec2> pixel = view().toScreen(point);
	ASSERT_TRUE(pixel.has_value());
	EXPECT_GT(pixel->x, 500.0f);
	EXPECT_LT(pixel->y, 350.0f);	// up
	const lattice::geometry::Ray ray = view().rayAt(*pixel);
	expectNear(ray.at((point - ray.origin).length()), point, 1e-3f);
	EXPECT_NEAR(view().metresPerPixel(Vec3()), 10.0f / 600.0f, 1e-5f);
}

TEST_F(EditorHandles, WhatIsBehindTheCameraIsCut)
{
	EXPECT_FALSE(view().toScreen(Vec3(0.0f, 0.0f, -6.0f)).has_value());
	EXPECT_FALSE(view().toScreen(Vec3(0.0f, 0.0f, -6.0f), Vec3(1.0f, 0.0f, -9.0f)).has_value());
	const auto cut = view().toScreen(Vec3(1.0f, 0.0f, 5.0f), Vec3(1.0f, 0.0f, -10.0f));
	ASSERT_TRUE(cut.has_value());
	EXPECT_TRUE(std::isfinite(cut->to.x));
	EXPECT_GT(cut->to.x, cut->from.x);
}

TEST_F(EditorHandles, AnArrowMovesAlongItsAxis)
{
	const float metres = 10.0f / 600.0f;
	expectNear(drag<Vec3>(Part::X, { 60.0f, 45.0f }), Vec3(60.0f * metres, 0.0f, 0.0f), 0.02f);
	expectNear(drag<Vec3>(Part::Y, { 0.0f, -60.0f }), Vec3(0.0f, 60.0f * metres, 0.0f), 0.02f);
	expectNear(drag<Vec3>(Part::All, { 60.0f, -30.0f }), Vec3(60.0f * metres, 30.0f * metres, 0.0f), 0.02f);
}

// The camera looks from the side: the blue arrow can be seen.
TEST_F(EditorHandles, AnArrowThatGoesAwayIsFollowed)
{
	camera->node().transform()->setPosition(Vec3(-4.0f, 0.0f, -4.0f));
	camera->node().transform()->setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, toRadians(45.0f)));
	handles.place(moved, view());
	const std::optional<Vec2> grip = handles.grip(Part::Z);
	ASSERT_TRUE(grip.has_value());
	const Vec3 position = drag<Vec3>(Part::Z, *view().toScreen(Vec3(0.0f, 0.0f, 2.0f)) - *view().toScreen(Vec3()));
	EXPECT_NEAR(position.x, 0.0f, 1e-4f);
	EXPECT_NEAR(position.y, 0.0f, 1e-4f);
	EXPECT_GT(position.z, 1.0f);
}

TEST_F(EditorHandles, TheValueIsInTheSpaceOfTheParent)
{
	parent->setPosition(Vec3(1.0f, 0.0f, 0.0f));
	parent->setRotation(Quat::fromAxisAngle(Vec3::UNIT_Z, toRadians(90.0f)));
	parent->setScale(Vec3(2.0f, 2.0f, 2.0f));
	const Vec3 before = moved->worldPosition();
	moved->setPosition(drag<Vec3>(Part::X, { 60.0f, 0.0f }));
	expectNear(moved->worldPosition(), before + Vec3(1.0f, 0.0f, 0.0f), 0.02f);

	handles.setMode(HandleMode::Turn);
	const Quat turn = moved->worldRotation();
	moved->setRotation(drag<Quat>(Part::X, { 0.0f, 30.0f }));
	const Vec3 axis = (moved->worldRotation() * turn.conjugate()) * Vec3::UNIT_X;
	expectNear(axis, Vec3::UNIT_X, 1e-3f);	// it turned around the x of the world
	EXPECT_GT(((moved->worldRotation() * turn.conjugate()) * Vec3::UNIT_Y).distance(Vec3::UNIT_Y), 0.1f);
}

TEST_F(EditorHandles, TheAxesOfTheNodeCanBeUsed)
{
	moved->setRotation(Quat::fromAxisAngle(Vec3::UNIT_Z, toRadians(90.0f)));
	handles.setLocal(true);
	const Vec3 position = drag<Vec3>(Part::X, { 0.0f, -60.0f });	// its x goes up, or down
	EXPECT_NEAR(position.x, 0.0f, 1e-3f);
	EXPECT_NEAR(position.y, 1.0f, 0.02f);
}

// The point that the mouse holds stays under it.
TEST_F(EditorHandles, ACircleTurnsWithTheMouse)
{
	camera->node().transform()->setPosition(Vec3(0.0f, 4.0f, -4.0f));
	camera->node().transform()->setRotation(Quat::fromAxisAngle(Vec3::UNIT_X, toRadians(45.0f)));
	handles.setMode(HandleMode::Turn);
	EXPECT_EQ(handles.field(), "rotation");
	const Quat rotation = drag<Quat>(Part::Y, { 40.0f, 0.0f });
	const Vec3 front = rotation * Vec3(0.0f, 0.0f, -1.0f);	// what faced the camera
	EXPECT_GT(front.x, 0.2f);	// to the right, as the mouse
	EXPECT_NEAR(front.y, 0.0f, 1e-4f);
}

TEST_F(EditorHandles, AScaleIsNeverFlat)
{
	handles.setMode(HandleMode::Scale);
	moved->setScale(Vec3(2.0f, 1.0f, 1.0f));
	expectNear(drag<Vec3>(Part::X, { 90.0f, 0.0f }), Vec3(4.0f, 1.0f, 1.0f), 0.05f);
	expectNear(drag<Vec3>(Part::All, { 90.0f, -90.0f }), Vec3(4.0f, 2.0f, 2.0f), 0.05f);
	EXPECT_GT(drag<Vec3>(Part::X, { -900.0f, 0.0f }).x, 0.0f);
}

TEST_F(EditorHandles, WithoutANodeThereIsNothing)
{
	handles.place(nullptr, view());
	EXPECT_FALSE(handles.press({ 500.0f, 350.0f }));
	lattice::ui::DrawList list;
	list.begin({ 1'000.0f, 700.0f });
	handles.draw(list);
	EXPECT_TRUE(list.vertices().empty());
	handles.place(moved, view());
	EXPECT_FALSE(handles.partAt({ 800.0f, 600.0f }).has_value());
	for (const HandleMode mode : { HandleMode::Move, HandleMode::Turn, HandleMode::Scale })
	{
		handles.setMode(mode);
		handles.draw(list);
	}
	EXPECT_FALSE(list.vertices().empty());
}

TEST(EditorCameraShow, SeesTheWholeObject)
{
	lattice::editor::EditorCamera camera;
	const Vec3 forward = camera.forward();
	camera.show(Vec3(10.0f, 0.0f, 0.0f), 2.0f);
	expectNear(camera.forward(), forward, 1e-5f);
	expectNear((Vec3(10.0f, 0.0f, 0.0f) - camera.position()).normalisedCopy(), forward, 1e-4f);
	EXPECT_NEAR(camera.position().distance(Vec3(10.0f, 0.0f, 0.0f)), 4.0f, 0.1f);	// 60 degrees
}
