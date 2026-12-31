#include <gtest/gtest.h>

#include <vector>

#include "Math/Vector.h"
#include "Platform/Event.h"
#include "UI/Interface.h"
#include "UI/Panel.h"
#include "UI/Stack.h"
#include "UI/TestWidgets.h"

// ADR-0029, section 7: the mouse goes to the widget under it, then to its parents until one takes it. No window needed.

namespace {
	using lattice::math::Vec2;
	using lattice::math::Vec4;
	using lattice::platform::MouseButton;
	using lattice::platform::MouseButtonPressed;
	using lattice::platform::MouseButtonReleased;
	using lattice::platform::MouseMoved;
	using lattice::platform::WindowFocusChanged;
	using lattice::ui::Column;
	using lattice::ui::Interface;
	using lattice::ui::Panel;

	// Takes one button of the mouse, and remembers what it hears.
	class Listener : public lattice::tests::FixedWidget {
	public:
		explicit Listener(MouseButton button) : FixedWidget(100.0f, 20.0f), _button(button) {}

		int asked = 0;
		std::vector<Vec2> released;

	protected:
		bool onMousePressed(MouseButton button, const Vec2& /*position*/) override
		{
			++asked;
			return button == _button;
		}
		void onMouseReleased(MouseButton button, const Vec2& position) override
		{
			EXPECT_EQ(button, _button);
			EXPECT_FALSE(isPressed());	// it has already let go
			released.push_back(position);
		}

	private:
		MouseButton _button;
	};

	// Two widgets one above the other: y from 0 to 20, then from 20 to 40. Nothing below.
	class UiInterface : public testing::Test {
	protected:
		void SetUp() override
		{
			Column& column = interface.root().addChild<Column>();
			first = &column.addChild<Listener>(MouseButton::Left);
			second = &column.addChild<Listener>(MouseButton::Left);
			interface.arrange(kWindow);
		}

		bool press(MouseButton button = MouseButton::Left) { return interface.handle(MouseButtonPressed{ button }); }
		bool release(MouseButton button = MouseButton::Left) { return interface.handle(MouseButtonReleased{ button }); }
		void move(float x, float y) { EXPECT_FALSE(interface.handle(MouseMoved{ x, y })); }

		static constexpr Vec2 kWindow{ 100.0f, 100.0f };
		Interface interface;
		Listener* first = nullptr;
		Listener* second = nullptr;
	};
}

TEST_F(UiInterface, TheRootIsAsLargeAsTheWindow)
{
	lattice::tests::expectRect(interface.root().rect(), { 0.0f, 0.0f, 100.0f, 100.0f });
}

TEST_F(UiInterface, NothingIsHoveredBeforeTheMouseMoves)
{
	EXPECT_FALSE(interface.root().isHovered());
	EXPECT_FALSE(press());
	EXPECT_EQ(first->asked, 0);
}

TEST_F(UiInterface, TheOneUnderTheMouseIsHoveredAndItsParentsToo)
{
	move(50.0f, 10.0f);
	EXPECT_TRUE(first->isHovered());
	EXPECT_FALSE(second->isHovered());
	EXPECT_TRUE(first->parent()->isHovered());
	EXPECT_TRUE(interface.root().isHovered());

	move(50.0f, 30.0f);
	EXPECT_FALSE(first->isHovered());
	EXPECT_TRUE(second->isHovered());
	EXPECT_TRUE(second->parent()->isHovered());

	move(500.0f, 30.0f);
	EXPECT_FALSE(second->isHovered());
	EXPECT_FALSE(interface.root().isHovered());
}

// A widget can come under a mouse that does not move.
TEST_F(UiInterface, ArrangingAgainChangesWhatIsHovered)
{
	move(50.0f, 30.0f);
	first->wanted.y = 40.0f;
	interface.arrange(kWindow);
	EXPECT_TRUE(first->isHovered());
	EXPECT_FALSE(second->isHovered());
}

TEST_F(UiInterface, TheOneThatTakesTheButtonHearsOfItsRelease)
{
	move(50.0f, 10.0f);
	EXPECT_TRUE(press());
	EXPECT_TRUE(first->isPressed());
	EXPECT_TRUE(first->released.empty());
	EXPECT_TRUE(release());
	EXPECT_FALSE(first->isPressed());
	ASSERT_EQ(first->released.size(), 1u);
	EXPECT_FLOAT_EQ(first->released[0].y, 10.0f);
	EXPECT_EQ(second->asked, 0);
}

// The game must have what the widgets do not want, and the release that goes with it.
TEST_F(UiInterface, WhatNobodyTakesIsForTheGame)
{
	move(50.0f, 10.0f);
	EXPECT_FALSE(press(MouseButton::Right));
	EXPECT_EQ(first->asked, 1);
	EXPECT_FALSE(first->isPressed());
	EXPECT_FALSE(release(MouseButton::Right));

	move(50.0f, 80.0f);	// below the two widgets
	EXPECT_FALSE(press());
	move(50.0f, 10.0f);
	EXPECT_FALSE(release());
	EXPECT_TRUE(first->released.empty());
	EXPECT_FALSE(interface.handle(lattice::platform::KeyPressed{}));
}

TEST_F(UiInterface, AParentCanTakeWhatItsChildLeaves)
{
	Listener& parent = interface.root().addChild<Listener>(MouseButton::Right);	// in front, in the whole window
	Listener& child = parent.addChild<Listener>(MouseButton::Left);
	interface.arrange(kWindow);
	child.arrange({ 0.0f, 0.0f, 100.0f, 100.0f });	// a Listener does not place its children
	move(50.0f, 50.0f);
	EXPECT_TRUE(press(MouseButton::Right));
	EXPECT_EQ(child.asked, 1);
	EXPECT_TRUE(parent.isPressed());
	EXPECT_FALSE(child.isPressed());
	EXPECT_TRUE(release(MouseButton::Right));
	EXPECT_EQ(parent.released.size(), 1u);
	EXPECT_TRUE(child.released.empty());
}

// It keeps the mouse until the button goes up, even outside: no other one lights up.
TEST_F(UiInterface, APressedOneKeepsTheMouse)
{
	move(50.0f, 10.0f);
	press();
	EXPECT_TRUE(first->isHovered());
	move(50.0f, 30.0f);
	EXPECT_TRUE(first->isPressed());
	EXPECT_FALSE(first->isHovered());
	EXPECT_FALSE(second->isHovered());
	EXPECT_TRUE(release());
	ASSERT_EQ(first->released.size(), 1u);
	EXPECT_FLOAT_EQ(first->released[0].y, 30.0f);	// outside of it
	EXPECT_TRUE(second->isHovered());	// at once, without a move
	EXPECT_TRUE(second->released.empty());
}

TEST_F(UiInterface, AnotherButtonMeanwhileDoesNothing)
{
	move(50.0f, 10.0f);
	press();
	EXPECT_TRUE(press(MouseButton::Right));
	EXPECT_EQ(first->asked, 1);
	release(MouseButton::Right);
	EXPECT_TRUE(first->isPressed());
	EXPECT_TRUE(first->released.empty());
	EXPECT_TRUE(release());
	EXPECT_EQ(first->released.size(), 1u);
}

TEST_F(UiInterface, LosingTheFocusLetsGoWithoutAWord)
{
	move(50.0f, 10.0f);
	press();
	interface.handle(WindowFocusChanged{ false });
	EXPECT_FALSE(first->isPressed());
	EXPECT_FALSE(first->isHovered());
	EXPECT_FALSE(interface.root().isHovered());
	EXPECT_FALSE(release());
	EXPECT_TRUE(first->released.empty());
}

TEST(UiPanelMouse, APanelStopsTheClicks)
{
	Interface interface;
	interface.root().addChild<Panel>(Vec4(1.0f, 1.0f, 1.0f, 1.0f));
	interface.arrange({ 100.0f, 100.0f });
	interface.handle(MouseMoved{ 50.0f, 50.0f });
	EXPECT_TRUE(interface.handle(MouseButtonPressed{ MouseButton::Right }));
	EXPECT_TRUE(interface.handle(MouseButtonReleased{ MouseButton::Right }));
}
