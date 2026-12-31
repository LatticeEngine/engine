#include <gtest/gtest.h>

#include <limits>

#include "UI/Rect.h"

// ADR-0029, section 7: a place on the screen.

using lattice::ui::intersection;
using lattice::ui::Rect;

TEST(UiRect, IsEmptyWithoutASize)
{
	EXPECT_TRUE(Rect{}.isEmpty());
	EXPECT_TRUE((Rect{ 5.0f, 5.0f, 0.0f, 10.0f }).isEmpty());
	EXPECT_TRUE((Rect{ 5.0f, 5.0f, 10.0f, 0.0f }).isEmpty());
	EXPECT_TRUE((Rect{ 5.0f, 5.0f, -10.0f, 10.0f }).isEmpty());
	EXPECT_TRUE((Rect{ 5.0f, 5.0f, 10.0f, -10.0f }).isEmpty());
	EXPECT_FALSE((Rect{ -5.0f, -5.0f, 1.0f, 1.0f }).isEmpty());	// its place does not matter
}

// NaN is neither above nor below 0.
TEST(UiRect, ASizeThatIsNotANumberIsEmpty)
{
	constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
	EXPECT_TRUE((Rect{ 0.0f, 0.0f, kNaN, 10.0f }).isEmpty());
	EXPECT_TRUE((Rect{ 0.0f, 0.0f, 10.0f, kNaN }).isEmpty());
}

TEST(UiRect, ContainsItsLeftAndItsTopButNotTheOtherSides)
{
	const Rect rect{ 10.0f, 20.0f, 30.0f, 40.0f };
	EXPECT_TRUE(rect.contains({ 25.0f, 40.0f }));
	EXPECT_TRUE(rect.contains({ 10.0f, 20.0f }));
	EXPECT_FALSE(rect.contains({ 40.0f, 30.0f }));	// the right side
	EXPECT_FALSE(rect.contains({ 20.0f, 60.0f }));	// the bottom
	EXPECT_FALSE(rect.contains({ 9.0f, 30.0f }));
	EXPECT_FALSE(rect.contains({ 20.0f, 19.0f }));
	EXPECT_FALSE(Rect{}.contains({ 0.0f, 0.0f }));
}

TEST(UiRect, TheIntersectionIsInBoth)
{
	const Rect a{ 0.0f, 0.0f, 100.0f, 50.0f };
	const Rect b{ 60.0f, 20.0f, 100.0f, 100.0f };
	const Rect common{ 60.0f, 20.0f, 40.0f, 30.0f };
	EXPECT_EQ(intersection(a, b), common);
	EXPECT_EQ(intersection(b, a), common);
}

TEST(UiRect, OneInsideTheOtherIsTheIntersection)
{
	const Rect window{ 0.0f, 0.0f, 100.0f, 100.0f };
	const Rect button{ 10.0f, 20.0f, 30.0f, 15.0f };
	EXPECT_EQ(intersection(window, button), button);
	EXPECT_EQ(intersection(button, window), button);
	EXPECT_EQ(intersection(button, button), button);
}

TEST(UiRect, TwoThatDoNotMeetHaveNothingInCommon)
{
	const Rect a{ 0.0f, 0.0f, 10.0f, 10.0f };
	EXPECT_EQ(intersection(a, { 20.0f, 0.0f, 10.0f, 10.0f }), Rect{});
	EXPECT_EQ(intersection(a, { 0.0f, 20.0f, 10.0f, 10.0f }), Rect{});
	EXPECT_EQ(intersection(a, { 10.0f, 0.0f, 10.0f, 10.0f }), Rect{});	// they only share a side
	EXPECT_EQ(intersection(a, Rect{}), Rect{});
}
