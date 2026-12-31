#include <gtest/gtest.h>

#include <cmath>

#include "EditorCamera.h"
#include "Math/Vector.h"

// ADR-0029, section 8: the camera of the editor.

namespace {
	using lattice::editor::EditorCamera;
	using lattice::math::Vec3;

	void expectNear(const Vec3& actual, const Vec3& expected)
	{
		EXPECT_NEAR(actual.x, expected.x, 1e-4f);
		EXPECT_NEAR(actual.y, expected.y, 1e-4f);
		EXPECT_NEAR(actual.z, expected.z, 1e-4f);
	}
}

TEST(EditorCameraTest, StartsAboveTheGroundAndLooksDownAtTheMiddle)
{
	const EditorCamera camera;
	EXPECT_GT(camera.position().y, 0.0f);
	EXPECT_LT(camera.position().z, 0.0f);
	EXPECT_LT(camera.forward().y, 0.0f);
	EXPECT_GT(camera.forward().z, 0.0f);
}

TEST(EditorCameraTest, TurnsAsTheMouseMoves)
{
	EditorCamera camera;
	const Vec3 before = camera.forward();
	camera.turn({ 100.0f, 0.0f });
	EXPECT_GT(camera.forward().x, before.x);	// to the right
	EXPECT_NEAR(camera.forward().y, before.y, 1e-5f);
	camera.turn({ 0.0f, 50.0f });
	EXPECT_LT(camera.forward().y, before.y);	// down
}

TEST(EditorCameraTest, NeverTurnsOver)
{
	EditorCamera camera;
	for (const float pixels : { 10'000.0f, -20'000.0f }) {
		camera.turn({ 0.0f, pixels });
		EXPECT_GT(camera.forward().z, 0.0f);
		EXPECT_GT(std::abs(camera.forward().y), 0.99f);
	}
}

TEST(EditorCameraTest, MovesWhereItLooks)
{
	EditorCamera camera;
	const Vec3 start = camera.position();
	camera.move({ 0.0f, 0.0f, 2.0f });
	expectNear(camera.position(), start + camera.forward() * 2.0f);
	camera.move({ 0.0f, 0.0f, -2.0f });
	camera.move({ 3.0f, 0.0f, 0.0f });
	expectNear(camera.position(), start + Vec3(3.0f, 0.0f, 0.0f));
	camera.move({ 0.0f, 1.0f, 0.0f });	// up in the world, even when it looks down
	expectNear(camera.position(), start + Vec3(3.0f, 1.0f, 0.0f));
}
