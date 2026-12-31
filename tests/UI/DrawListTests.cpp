#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Math/Vector.h"
#include "UI/DrawList.h"
#include "UI/Rect.h"

// ADR-0029, section 7: what an interface draws, as a list of triangles. No window and no GPU here.

namespace {
	using lattice::math::Vec2;
	using lattice::math::Vec4;
	using lattice::ui::DrawList;
	using lattice::ui::Rect;
	using lattice::ui::Vertex;

	const Vec4 kRed(1.0f, 0.0f, 0.0f, 1.0f);
	const Rect kWindow{ 0.0f, 0.0f, 200.0f, 100.0f };

	class UiDrawList : public ::testing::Test {
	protected:
		void SetUp() override { list.begin(Vec2(kWindow.width, kWindow.height)); }

		// Nothing is drawn.
		void expectNothing()
		{
			EXPECT_TRUE(list.vertices().empty());
			EXPECT_TRUE(list.indices().empty());
			EXPECT_TRUE(list.commands().empty());
		}

		DrawList list;
	};
}

TEST_F(UiDrawList, StartsEmpty)
{
	expectNothing();
}

TEST_F(UiDrawList, ARectangleIsTwoTriangles)
{
	list.addRect({ 10.0f, 20.0f, 30.0f, 40.0f }, kRed);
	ASSERT_EQ(list.vertices().size(), 4u);	// the two triangles share two corners
	ASSERT_EQ(list.indices().size(), 6u);

	// Twice the area of each triangle: above 0 when it is clockwise on the screen, where y goes down.
	float area = 0.0f;
	for (std::size_t i = 0; i < 6; i += 3) {
		ASSERT_LT(list.indices()[i], 4u);
		ASSERT_LT(list.indices()[i + 1], 4u);
		ASSERT_LT(list.indices()[i + 2], 4u);
		const Vec2 a = list.vertices()[list.indices()[i]].position;
		const Vec2 b = list.vertices()[list.indices()[i + 1]].position;
		const Vec2 c = list.vertices()[list.indices()[i + 2]].position;
		const float triangle = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
		EXPECT_FLOAT_EQ(triangle, 30.0f * 40.0f) << "triangle " << i / 3;
		area += triangle / 2.0f;
	}
	EXPECT_FLOAT_EQ(area, 30.0f * 40.0f);

	int corners = 0;	// one bit for each
	for (const Vertex& vertex : list.vertices()) {
		EXPECT_TRUE(vertex.position.x == 10.0f || vertex.position.x == 40.0f) << vertex.position.x;
		EXPECT_TRUE(vertex.position.y == 20.0f || vertex.position.y == 60.0f) << vertex.position.y;
		corners |= 1 << ((vertex.position.x == 40.0f ? 1 : 0) + (vertex.position.y == 60.0f ? 2 : 0));
	}
	EXPECT_EQ(corners, 0b1111);
}

TEST_F(UiDrawList, TheColorIsMultipliedByItsAlpha)
{
	list.addRect({ 0.0f, 0.0f, 10.0f, 10.0f }, Vec4(1.0f, 0.5f, 0.0f, 0.5f));
	ASSERT_EQ(list.vertices().size(), 4u);
	for (const Vertex& vertex : list.vertices())
		EXPECT_EQ(vertex.color, Vec4(0.5f, 0.25f, 0.0f, 0.5f));
}

TEST_F(UiDrawList, RectanglesOfTheSameClipAreDrawnTogether)
{
	list.addRect({ 0.0f, 0.0f, 10.0f, 10.0f }, kRed);
	list.addRect({ 20.0f, 0.0f, 10.0f, 10.0f }, kRed);
	list.addRect({ 40.0f, 0.0f, 10.0f, 10.0f }, kRed);
	ASSERT_EQ(list.commands().size(), 1u);
	EXPECT_EQ(list.commands()[0].clip, kWindow);
	EXPECT_EQ(list.commands()[0].firstIndex, 0u);
	EXPECT_EQ(list.commands()[0].indexCount, 18u);
	// Each one has its own corners, in the order they were added.
	ASSERT_EQ(list.vertices().size(), 12u);
	ASSERT_EQ(list.indices().size(), 18u);
	for (std::size_t i = 0; i < list.indices().size(); ++i)
		EXPECT_EQ(list.indices()[i] / 4, i / 6) << i;
}

TEST_F(UiDrawList, WhatCannotBeSeenIsNotAdded)
{
	list.addRect({ 10.0f, 10.0f, 0.0f, 10.0f }, kRed);
	list.addRect({ 10.0f, 10.0f, 10.0f, -10.0f }, kRed);
	list.addRect({ 10.0f, 10.0f, 10.0f, 10.0f }, Vec4(1.0f, 1.0f, 1.0f, 0.0f));
	list.addRect({ 300.0f, 10.0f, 10.0f, 10.0f }, kRed);	// on the right of the window
	list.addRect({ -50.0f, 10.0f, 10.0f, 10.0f }, kRed);	// on its left
	expectNothing();
}

// The GPU cuts it: the corners stay where they are, for the images and the letters to come.
TEST_F(UiDrawList, ARectangleThatGoesOutKeepsItsCorners)
{
	list.addRect({ 150.0f, 50.0f, 500.0f, 500.0f }, kRed);
	ASSERT_EQ(list.vertices().size(), 4u);
	float right = 0.0f;
	for (const Vertex& vertex : list.vertices())
		right = vertex.position.x > right ? vertex.position.x : right;
	EXPECT_EQ(right, 650.0f);
	ASSERT_EQ(list.commands().size(), 1u);
	EXPECT_EQ(list.commands()[0].clip, kWindow);
}

TEST_F(UiDrawList, AClipCutsWhatComesAfter)
{
	const Rect panel{ 10.0f, 10.0f, 50.0f, 50.0f };
	list.addRect(kWindow, kRed);
	list.pushClip(panel);
	list.addRect({ 0.0f, 0.0f, 100.0f, 20.0f }, kRed);
	list.addRect({ 100.0f, 10.0f, 20.0f, 20.0f }, kRed);	// in the window, not in the panel
	list.popClip();
	list.addRect(kWindow, kRed);
	ASSERT_EQ(list.commands().size(), 3u);
	EXPECT_EQ(list.commands()[0].clip, kWindow);
	EXPECT_EQ(list.commands()[1].clip, panel);
	EXPECT_EQ(list.commands()[2].clip, kWindow);
	for (std::uint32_t i = 0; i < 3; ++i) {
		EXPECT_EQ(list.commands()[i].firstIndex, 6 * i);
		EXPECT_EQ(list.commands()[i].indexCount, 6u);
	}
}

TEST_F(UiDrawList, AClipStaysInTheOneBefore)
{
	list.pushClip({ 100.0f, 0.0f, 500.0f, 50.0f });	// goes out of the window
	list.addRect(kWindow, kRed);
	list.pushClip({ 0.0f, 20.0f, 150.0f, 500.0f });
	list.addRect(kWindow, kRed);
	list.popClip();
	list.addRect(kWindow, kRed);
	ASSERT_EQ(list.commands().size(), 3u);
	const Rect outer{ 100.0f, 0.0f, 100.0f, 50.0f };
	const Rect inner{ 100.0f, 20.0f, 50.0f, 30.0f };
	EXPECT_EQ(list.commands()[0].clip, outer);
	EXPECT_EQ(list.commands()[1].clip, inner);
	EXPECT_EQ(list.commands()[2].clip, outer);
}

TEST_F(UiDrawList, AClipWithoutPixelsHidesEverything)
{
	list.pushClip({ 300.0f, 0.0f, 10.0f, 10.0f });
	list.addRect(kWindow, kRed);
	list.pushClip(kWindow);	// wide, but in a hidden one
	list.addRect(kWindow, kRed);
	expectNothing();
}

// Between two rectangles, a clip that was not used starts no command.
TEST_F(UiDrawList, AClipThatDrawsNothingCostsNothing)
{
	list.addRect({ 0.0f, 0.0f, 10.0f, 10.0f }, kRed);
	list.pushClip({ 50.0f, 50.0f, 10.0f, 10.0f });
	list.popClip();
	list.addRect({ 20.0f, 0.0f, 10.0f, 10.0f }, kRed);
	ASSERT_EQ(list.commands().size(), 1u);
	EXPECT_EQ(list.commands()[0].indexCount, 12u);
}

TEST_F(UiDrawList, BeginForgetsTheFrameBefore)
{
	list.pushClip({ 0.0f, 0.0f, 5.0f, 5.0f });	// never popped
	list.addRect(kWindow, kRed);
	list.begin(Vec2(400.0f, 300.0f));
	expectNothing();
	list.addRect({ 300.0f, 200.0f, 10.0f, 10.0f }, kRed);
	ASSERT_EQ(list.commands().size(), 1u);
	const Rect window{ 0.0f, 0.0f, 400.0f, 300.0f };
	EXPECT_EQ(list.commands()[0].clip, window);
	EXPECT_EQ(list.commands()[0].firstIndex, 0u);
	ASSERT_EQ(list.indices().size(), 6u);
	EXPECT_LT(list.indices()[0], 4u);
}

TEST_F(UiDrawList, AnImageHasItsOwnCommand)
{
	const lattice::rhi::TextureHandle first{ 1, 1 };
	const lattice::rhi::TextureHandle second{ 2, 1 };
	list.addRect({ 0.0f, 0.0f, 10.0f, 10.0f }, kRed);
	list.addImage({ 10.0f, 20.0f, 30.0f, 40.0f }, first);
	list.addImage({ 50.0f, 20.0f, 30.0f, 40.0f }, first);
	list.addImage({ 90.0f, 20.0f, 30.0f, 40.0f }, second);
	list.addRect({ 0.0f, 0.0f, 10.0f, 10.0f }, kRed);
	ASSERT_EQ(list.commands().size(), 4u);
	EXPECT_TRUE(list.commands()[0].image.isNull());
	EXPECT_EQ(list.commands()[1].image, first);
	EXPECT_EQ(list.commands()[1].indexCount, 12u);	// the two together
	EXPECT_EQ(list.commands()[2].image, second);
	EXPECT_TRUE(list.commands()[3].image.isNull());

	const Vertex& topLeft = list.vertices()[4];
	const Vertex& bottomRight = list.vertices()[6];
	EXPECT_FLOAT_EQ(topLeft.imagePosition.x, 0.0f);
	EXPECT_FLOAT_EQ(topLeft.imagePosition.y, 0.0f);
	EXPECT_FLOAT_EQ(bottomRight.position.y, 60.0f);
	EXPECT_FLOAT_EQ(bottomRight.imagePosition.x, 1.0f);
	EXPECT_FLOAT_EQ(bottomRight.imagePosition.y, 1.0f);
}

TEST_F(UiDrawList, NoImageDrawsNothing)
{
	list.addImage(kWindow, {});
	list.addImage({ 500.0f, 0.0f, 10.0f, 10.0f }, { 1, 1 });	// outside the window
	expectNothing();
}
