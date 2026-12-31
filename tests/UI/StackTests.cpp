#include <gtest/gtest.h>

#include "UI/Stack.h"
#include "UI/TestWidgets.h"

// ADR-0029, section 7: a column and a row place their children one after the other.

namespace {
	using lattice::tests::expectRect;
	using lattice::tests::expectSize;
	using lattice::tests::FixedWidget;
	using lattice::ui::Column;
	using lattice::ui::Row;
	using lattice::ui::StackSpace;

	constexpr StackSpace kSpace{ .padding = 10.0f, .between = 4.0f };
}

TEST(UiStack, AColumnIsAsHighAsAllItsChildrenAndAsWideAsTheWidest)
{
	Column column;
	column.addChild<FixedWidget>(100.0f, 20.0f);
	column.addChild<FixedWidget>(60.0f, 30.0f);
	expectSize(column.measure(), 100.0f, 50.0f);
}

TEST(UiStack, ARowIsTheOtherWayRound)
{
	Row row;
	row.addChild<FixedWidget>(100.0f, 20.0f);
	row.addChild<FixedWidget>(60.0f, 30.0f);
	expectSize(row.measure(), 160.0f, 30.0f);
}

TEST(UiStack, TheSpaceCounts)
{
	Column column(kSpace);
	Row row(kSpace);
	for (int i = 0; i < 3; ++i) {
		column.addChild<FixedWidget>(50.0f, 20.0f);
		row.addChild<FixedWidget>(50.0f, 20.0f);
	}
	expectSize(column.measure(), 70.0f, 88.0f);	// 3 x 20, 2 x 4 between them, 2 x 10 around
	expectSize(row.measure(), 178.0f, 40.0f);
}

TEST(UiStack, WithoutChildrenOnlyThePaddingIsLeft)
{
	Column column(kSpace);
	expectSize(column.measure(), 20.0f, 20.0f);
	column.arrange({ 0.0f, 0.0f, 20.0f, 20.0f });
}

TEST(UiStack, AColumnGivesItsWidthToEachChild)
{
	Column column(kSpace);
	const FixedWidget& first = column.addChild<FixedWidget>(50.0f, 20.0f);
	const FixedWidget& second = column.addChild<FixedWidget>(80.0f, 30.0f);
	column.measure();
	column.arrange({ 100.0f, 200.0f, 300.0f, 400.0f });
	expectRect(first.rect(), { 110.0f, 210.0f, 280.0f, 20.0f });
	expectRect(second.rect(), { 110.0f, 234.0f, 280.0f, 30.0f });
}

TEST(UiStack, ARowGivesItsHeightToEachChild)
{
	Row row(kSpace);
	const FixedWidget& first = row.addChild<FixedWidget>(50.0f, 20.0f);
	const FixedWidget& second = row.addChild<FixedWidget>(80.0f, 30.0f);
	row.measure();
	row.arrange({ 100.0f, 200.0f, 300.0f, 400.0f });
	expectRect(first.rect(), { 110.0f, 210.0f, 50.0f, 380.0f });
	expectRect(second.rect(), { 164.0f, 210.0f, 80.0f, 380.0f });
}

// A size below 0 would turn a rectangle inside out.
TEST(UiStack, APlaceSmallerThanThePaddingGivesNoNegativeSize)
{
	Column column(kSpace);
	Row row(kSpace);
	const FixedWidget& inColumn = column.addChild<FixedWidget>(50.0f, 20.0f);
	const FixedWidget& inRow = row.addChild<FixedWidget>(50.0f, 20.0f);
	column.measure();
	row.measure();
	column.arrange({ 0.0f, 0.0f, 5.0f, 5.0f });
	row.arrange({ 0.0f, 0.0f, 5.0f, 5.0f });
	EXPECT_FLOAT_EQ(inColumn.rect().width, 0.0f);
	EXPECT_FLOAT_EQ(inRow.rect().height, 0.0f);
}

TEST(UiStack, WhatFillsTakesTheRoomThatIsLeft)
{
	Column column(kSpace);
	Row row(kSpace);
	for (lattice::ui::Stack* const stack : { static_cast<lattice::ui::Stack*>(&column), static_cast<lattice::ui::Stack*>(&row) }) {
		stack->addChild<FixedWidget>(30.0f, 20.0f);
		stack->addChild<FixedWidget>(50.0f, 50.0f).setFilling(true);
		stack->addChild<FixedWidget>(30.0f, 20.0f);
		stack->measure();
		stack->arrange({ 0.0f, 0.0f, 200.0f, 200.0f });
	}
	// 200, less 20 around, 8 between, and the two others.
	expectRect(column.children()[1]->rect(), { 10.0f, 34.0f, 180.0f, 132.0f });
	expectRect(column.children()[2]->rect(), { 10.0f, 170.0f, 180.0f, 20.0f });
	expectRect(row.children()[1]->rect(), { 44.0f, 10.0f, 112.0f, 180.0f });
	expectRect(row.children()[2]->rect(), { 160.0f, 10.0f, 30.0f, 180.0f });
}

TEST(UiStack, SeveralThatFillShareTheRoom)
{
	Column column;
	column.addChild<FixedWidget>(10.0f, 40.0f);
	column.addChild<FixedWidget>(10.0f, 5.0f).setFilling(true);
	column.addChild<FixedWidget>(10.0f, 80.0f).setFilling(true);
	column.measure();
	column.arrange({ 0.0f, 0.0f, 10.0f, 100.0f });
	expectRect(column.children()[1]->rect(), { 0.0f, 40.0f, 10.0f, 30.0f });
	expectRect(column.children()[2]->rect(), { 0.0f, 70.0f, 10.0f, 30.0f });
	column.arrange({ 0.0f, 0.0f, 10.0f, 20.0f });	// no room left
	EXPECT_FLOAT_EQ(column.children()[1]->rect().height, 0.0f);
}

TEST(UiStack, ARowInAColumn)
{
	Column column(kSpace);
	column.addChild<FixedWidget>(100.0f, 20.0f);
	Row& row = column.addChild<Row>(StackSpace{ .between = 6.0f });
	row.addChild<FixedWidget>(30.0f, 25.0f);
	const FixedWidget& last = row.addChild<FixedWidget>(40.0f, 15.0f);
	expectSize(column.measure(), 120.0f, 69.0f);
	column.arrange({ 0.0f, 0.0f, 120.0f, 69.0f });
	expectRect(row.rect(), { 10.0f, 34.0f, 100.0f, 25.0f });
	expectRect(last.rect(), { 46.0f, 34.0f, 40.0f, 25.0f });
}
