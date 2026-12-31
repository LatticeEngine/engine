#include <gtest/gtest.h>

#include "UI/Pinned.h"
#include "UI/TestWidgets.h"

// ADR-0029, section 7: a panel in a corner of the window.

namespace {
	using lattice::tests::expectRect;
	using lattice::tests::expectSize;
	using lattice::tests::FixedWidget;
	using lattice::ui::Corner;
	using lattice::ui::Pinned;
	using lattice::ui::Rect;
	using lattice::ui::Widget;

	// A widget of 100 x 50 pinned with a margin of 10, in a place of 400 x 300 that starts at (20, 30).
	void expectPlace(Corner corner, const Rect& expected)
	{
		Pinned pinned(corner, 10.0f);
		const FixedWidget& child = pinned.addChild<FixedWidget>(100.0f, 50.0f);
		pinned.measure();
		pinned.arrange({ 20.0f, 30.0f, 400.0f, 300.0f });
		expectRect(child.rect(), expected);
	}
}

TEST(UiPinned, WouldLikeRoomForItsChildAndTheMargin)
{
	Pinned pinned(Corner::TopLeft, 10.0f);
	pinned.addChild<FixedWidget>(100.0f, 50.0f);
	expectSize(pinned.measure(), 120.0f, 70.0f);
}

TEST(UiPinned, TopLeft) { expectPlace(Corner::TopLeft, { 30.0f, 40.0f, 100.0f, 50.0f }); }
TEST(UiPinned, TopRight) { expectPlace(Corner::TopRight, { 310.0f, 40.0f, 100.0f, 50.0f }); }
TEST(UiPinned, BottomLeft) { expectPlace(Corner::BottomLeft, { 30.0f, 270.0f, 100.0f, 50.0f }); }
TEST(UiPinned, BottomRight) { expectPlace(Corner::BottomRight, { 310.0f, 270.0f, 100.0f, 50.0f }); }

// Two corners at once: the one in front does not hide the other.
TEST(UiPinned, TheMouseGoesThroughItsEmptyPart)
{
	Widget root;
	const FixedWidget& left = root.addChild<Pinned>(Corner::TopLeft, 0.0f).addChild<FixedWidget>(100.0f, 50.0f);
	const FixedWidget& right = root.addChild<Pinned>(Corner::BottomRight, 0.0f).addChild<FixedWidget>(100.0f, 50.0f);
	root.measure();
	root.arrange({ 0.0f, 0.0f, 400.0f, 300.0f });
	EXPECT_EQ(root.widgetAt({ 10.0f, 10.0f }), &left);
	EXPECT_EQ(root.widgetAt({ 390.0f, 290.0f }), &right);
	EXPECT_EQ(root.widgetAt({ 200.0f, 150.0f }), &root);
}
