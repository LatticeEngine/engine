#include <gtest/gtest.h>

#include "Platform/Event.h"
#include "UI/DrawList.h"
#include "UI/GlyphAtlas.h"
#include "UI/Interface.h"
#include "UI/Splitter.h"
#include "UI/TestWidgets.h"

// ADR-0029, section 8: panels whose borders are dragged. No window needed.

namespace {
	using lattice::platform::Cursor;
	using lattice::platform::MouseButton;
	using lattice::platform::MouseButtonPressed;
	using lattice::platform::MouseButtonReleased;
	using lattice::platform::MouseMoved;
	using lattice::tests::expectRect;
	using lattice::tests::FixedWidget;
	using lattice::ui::Direction;
	using lattice::ui::Interface;
	using lattice::ui::Side;
	using lattice::ui::Splitter;

	// A border of 5 pixels.
	class UiSplitter : public testing::Test {
	protected:
		Splitter& make(Direction direction, Side sized, float size)
		{
			splitter = &interface.root().addChild<Splitter>(direction, sized, size);
			first = &splitter->addChild<FixedWidget>(10.0f, 20.0f);
			second = &splitter->addChild<FixedWidget>(30.0f, 40.0f);
			interface.arrange({ 400.0f, 300.0f });
			return *splitter;
		}
		// Presses at one place, moves to another one, and places the widgets again.
		void drag(float fromX, float fromY, float toX, float toY)
		{
			interface.handle(MouseMoved{ fromX, fromY });
			interface.handle(MouseButtonPressed{ MouseButton::Left });
			interface.handle(MouseMoved{ toX, toY });
			interface.handle(MouseButtonReleased{ MouseButton::Left });
			interface.arrange({ 400.0f, 300.0f });
		}

		Interface interface;
		Splitter* splitter = nullptr;
		FixedWidget* first = nullptr;
		FixedWidget* second = nullptr;
	};
}

TEST_F(UiSplitter, OneHasItsSizeAndTheOtherTheRest)
{
	make(Direction::Right, Side::First, 100.0f);
	expectRect(first->rect(), { 0.0f, 0.0f, 100.0f, 300.0f });
	expectRect(second->rect(), { 105.0f, 0.0f, 295.0f, 300.0f });
	interface.arrange({ 600.0f, 200.0f });
	expectRect(first->rect(), { 0.0f, 0.0f, 100.0f, 200.0f });
	expectRect(second->rect(), { 105.0f, 0.0f, 495.0f, 200.0f });
}

TEST_F(UiSplitter, TheSecondOneCanBeTheOneThatKeepsItsSize)
{
	make(Direction::Down, Side::Second, 100.0f);
	expectRect(first->rect(), { 0.0f, 0.0f, 400.0f, 195.0f });
	expectRect(second->rect(), { 0.0f, 200.0f, 400.0f, 100.0f });
}

TEST_F(UiSplitter, ItWouldLikeTheRoomOfBoth)
{
	lattice::tests::expectSize(make(Direction::Right, Side::First, 100.0f).desiredSize(), 45.0f, 40.0f);
}

TEST_F(UiSplitter, TheBorderFollowsTheMouse)
{
	make(Direction::Right, Side::First, 100.0f);
	drag(102.0f, 50.0f, 152.0f, 60.0f);
	EXPECT_FLOAT_EQ(first->rect().width, 150.0f);
	EXPECT_FLOAT_EQ(splitter->size(), 150.0f);
}

TEST_F(UiSplitter, TheBorderFollowsTheMouseFromTheOtherSideToo)
{
	make(Direction::Down, Side::Second, 100.0f);
	drag(50.0f, 197.0f, 50.0f, 157.0f);
	EXPECT_FLOAT_EQ(first->rect().height, 155.0f);
	EXPECT_FLOAT_EQ(second->rect().height, 140.0f);
}

TEST_F(UiSplitter, NoneIsMadeTooSmall)
{
	make(Direction::Right, Side::First, 100.0f);
	drag(102.0f, 50.0f, -500.0f, 50.0f);
	EXPECT_FLOAT_EQ(first->rect().width, Splitter::kSmallest);
	drag(Splitter::kSmallest + 2.0f, 50.0f, 900.0f, 50.0f);
	EXPECT_FLOAT_EQ(second->rect().width, Splitter::kSmallest);
}

// The size comes back with the room.
TEST_F(UiSplitter, ASmallWindowDoesNotForgetTheSize)
{
	make(Direction::Right, Side::First, 200.0f);
	interface.arrange({ 65.0f, 300.0f });
	EXPECT_FLOAT_EQ(first->rect().width, 30.0f);
	EXPECT_FLOAT_EQ(second->rect().width, 30.0f);
	interface.arrange({ 0.0f, 0.0f });
	EXPECT_FLOAT_EQ(second->rect().width, 0.0f);
	interface.arrange({ 400.0f, 300.0f });
	EXPECT_FLOAT_EQ(first->rect().width, 200.0f);
}

// What a child leaves goes to its parents: it is not the border.
TEST_F(UiSplitter, AClickInAChildDoesNotTakeTheBorder)
{
	make(Direction::Right, Side::First, 100.0f);
	interface.handle(MouseMoved{ 50.0f, 50.0f });
	EXPECT_FALSE(interface.handle(MouseButtonPressed{ MouseButton::Left }));
	interface.handle(MouseMoved{ 102.0f, 50.0f });
	EXPECT_FALSE(interface.handle(MouseButtonPressed{ MouseButton::Right }));
}

TEST_F(UiSplitter, TheBorderSaysThatItMoves)
{
	const lattice::ui::SplitterStyle style;
	make(Direction::Right, Side::First, 100.0f);
	const auto red = [this] {
		lattice::ui::DrawList list;
		lattice::ui::GlyphAtlas atlas{ 64 };
		list.begin({ 400.0f, 300.0f });
		interface.draw({ list, atlas });
		expectRect(lattice::tests::drawnRect(list, 0), { 100.0f, 0.0f, 5.0f, 300.0f });
		return list.vertices()[0].color.x;
	};
	interface.handle(MouseMoved{ 50.0f, 50.0f });
	EXPECT_EQ(interface.cursor(), Cursor::Arrow);
	EXPECT_FLOAT_EQ(red(), style.color.x);
	interface.handle(MouseMoved{ 102.0f, 50.0f });
	EXPECT_EQ(interface.cursor(), Cursor::ResizeHorizontal);
	EXPECT_FLOAT_EQ(red(), style.active.x);
}
