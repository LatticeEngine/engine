#include <gtest/gtest.h>

#include "UI/Stack.h"
#include "UI/TestWidgets.h"
#include "UI/Widget.h"

// ADR-0029, section 7: a tree of widgets, placed in two passes. No GPU and no window needed.

namespace {
	using lattice::tests::expectRect;
	using lattice::tests::expectSize;
	using lattice::tests::FixedWidget;
	using lattice::ui::Rect;
	using lattice::ui::Widget;
}

TEST(UiWidget, KnowsItsChildrenAndItsParent)
{
	Widget root;
	Widget& first = root.addChild<Widget>();
	FixedWidget& second = root.addChild<FixedWidget>(10.0f, 20.0f);
	EXPECT_EQ(root.parent(), nullptr);
	EXPECT_EQ(first.parent(), &root);
	EXPECT_EQ(second.parent(), &root);
	ASSERT_EQ(root.children().size(), 2u);
	EXPECT_EQ(root.children()[0].get(), &first);
	EXPECT_EQ(root.children()[1].get(), &second);
}

TEST(UiWidget, HasNoSizeAtFirst)
{
	Widget widget;
	expectSize(widget.desiredSize(), 0.0f, 0.0f);
	EXPECT_TRUE(widget.rect().isEmpty());
	expectSize(widget.measure(), 0.0f, 0.0f);	// no children either
}

TEST(UiWidget, KeepsTheSizeItWouldLike)
{
	FixedWidget widget(120.0f, 30.0f);
	expectSize(widget.measure(), 120.0f, 30.0f);
	expectSize(widget.desiredSize(), 120.0f, 30.0f);
	widget.wanted.x = 50.0f;
	expectSize(widget.desiredSize(), 120.0f, 30.0f);	// not measured again yet
	widget.measure();
	expectSize(widget.desiredSize(), 50.0f, 30.0f);
}

TEST(UiWidget, HasRoomForTheWidestAndTheHighestChild)
{
	Widget root;
	root.addChild<FixedWidget>(100.0f, 10.0f);
	root.addChild<FixedWidget>(20.0f, 80.0f);
	expectSize(root.measure(), 100.0f, 80.0f);
}

TEST(UiWidget, IsAlreadyInItsPlaceWhenItPlacesItsChildren)
{
	FixedWidget widget(10.0f, 10.0f);
	widget.arrange({ 5.0f, 6.0f, 70.0f, 80.0f });
	expectRect(widget.rect(), { 5.0f, 6.0f, 70.0f, 80.0f });
	expectRect(widget.seen, { 5.0f, 6.0f, 70.0f, 80.0f });
}

TEST(UiWidget, GivesItsWholePlaceToEachChild)
{
	Widget root;
	const FixedWidget& first = root.addChild<FixedWidget>(100.0f, 10.0f);
	const FixedWidget& second = root.addChild<FixedWidget>(20.0f, 80.0f);
	root.measure();
	root.arrange({ 5.0f, 6.0f, 300.0f, 200.0f });
	expectRect(first.rect(), { 5.0f, 6.0f, 300.0f, 200.0f });
	expectRect(second.rect(), { 5.0f, 6.0f, 300.0f, 200.0f });
}

// Both passes go down to the last level, once each.
TEST(UiWidget, ThePassesReachTheWholeTree)
{
	Widget root;
	const FixedWidget& deep = root.addChild<Widget>().addChild<Widget>().addChild<FixedWidget>(40.0f, 50.0f);
	expectSize(root.measure(), 40.0f, 50.0f);
	root.arrange({ 0.0f, 0.0f, 60.0f, 60.0f });
	EXPECT_EQ(deep.measured, 1);
	EXPECT_EQ(deep.arranged, 1);
	expectRect(deep.rect(), { 0.0f, 0.0f, 60.0f, 60.0f });
}

TEST(UiWidget, TheMouseTouchesTheDeepestOne)
{
	Widget root;
	auto& column = root.addChild<lattice::ui::Column>(lattice::ui::StackSpace{ .padding = 10.0f });
	FixedWidget& first = column.addChild<FixedWidget>(50.0f, 20.0f);
	FixedWidget& second = column.addChild<FixedWidget>(50.0f, 20.0f);
	root.measure();
	root.arrange({ 0.0f, 0.0f, 100.0f, 100.0f });
	EXPECT_EQ(root.widgetAt({ 20.0f, 15.0f }), &first);
	EXPECT_EQ(root.widgetAt({ 20.0f, 30.0f }), &second);	// they touch: only one has the mouse
	EXPECT_EQ(root.widgetAt({ 20.0f, 80.0f }), &column);
	EXPECT_EQ(root.widgetAt({ 120.0f, 15.0f }), nullptr);
}

TEST(UiWidget, TheMouseTouchesTheOneInFront)
{
	Widget root;
	root.addChild<FixedWidget>(10.0f, 10.0f);
	FixedWidget& front = root.addChild<FixedWidget>(10.0f, 10.0f);
	root.arrange({ 0.0f, 0.0f, 100.0f, 100.0f });
	EXPECT_EQ(root.widgetAt({ 50.0f, 50.0f }), &front);	// the last one drawn
}

TEST(UiWidget, AHiddenOneIsNotTouchedButKeepsItsRoom)
{
	lattice::ui::Column column;
	FixedWidget& first = column.addChild<FixedWidget>(50.0f, 20.0f);
	FixedWidget& second = column.addChild<FixedWidget>(50.0f, 20.0f);
	EXPECT_TRUE(first.isVisible());
	first.setVisible(false);
	EXPECT_FALSE(first.isVisible());
	expectSize(column.measure(), 50.0f, 40.0f);
	column.arrange({ 0.0f, 0.0f, 50.0f, 40.0f });
	EXPECT_EQ(column.widgetAt({ 10.0f, 10.0f }), &column);
	EXPECT_EQ(column.widgetAt({ 10.0f, 30.0f }), &second);
	first.setVisible(true);
	EXPECT_EQ(column.widgetAt({ 10.0f, 10.0f }), &first);
	column.setVisible(false);
	EXPECT_EQ(column.widgetAt({ 10.0f, 10.0f }), nullptr);
}
