#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "Math/Vector.h"
#include "Platform/Event.h"
#include "UI/DrawList.h"
#include "UI/GlyphAtlas.h"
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

// The wheel, a move with the button down, and the keyboard.

namespace {
	using lattice::platform::Key;
	using lattice::platform::KeyPressed;
	using lattice::platform::KeyReleased;
	using lattice::platform::MouseWheel;
	using lattice::platform::TextInput;
	using lattice::ui::Modifiers;

	// Wants the keyboard, and takes every key but F1.
	class Writer : public lattice::tests::FixedWidget {
	public:
		Writer() : FixedWidget(100.0f, 20.0f) {}

		bool takesWheel = true;
		float notches = 0.0f;
		std::vector<Vec2> dragged;
		std::vector<Key> keys;
		Modifiers modifiers;	// of the last key
		std::u32string typed;

	protected:
		bool onMousePressed(MouseButton, const Vec2&) override { return true; }
		void onMouseDragged(const Vec2& position) override { dragged.push_back(position); }
		bool onMouseWheel(float turned) override
		{
			notches += turned;
			return takesWheel;
		}
		bool wantsKeyboard() const noexcept override { return true; }
		bool onKeyPressed(Key key, const Modifiers& with) override
		{
			keys.push_back(key);
			modifiers = with;
			return key != Key::F1;
		}
		bool onTextInput(char32_t character) override
		{
			typed += character;
			return true;
		}
		lattice::platform::Cursor cursor() const noexcept override { return lattice::platform::Cursor::Text; }
	};

	// Two of them, one above the other, then a Listener: 20 pixels each.
	class UiKeyboard : public testing::Test {
	protected:
		void SetUp() override
		{
			column = &interface.root().addChild<Column>();
			first = &column->addChild<Writer>();
			second = &column->addChild<Writer>();
			column->addChild<Listener>(MouseButton::Left);
			interface.arrange({ 100.0f, 100.0f });
		}

		void click(float y)
		{
			interface.handle(MouseMoved{ 50.0f, y });
			interface.handle(MouseButtonPressed{ MouseButton::Left });
			interface.handle(MouseButtonReleased{ MouseButton::Left });
		}

		Interface interface;
		Column* column = nullptr;
		Writer* first = nullptr;
		Writer* second = nullptr;
	};
}

TEST_F(UiKeyboard, AClickGivesTheKeyboard)
{
	EXPECT_FALSE(interface.handle(KeyPressed{ Key::W }));
	EXPECT_FALSE(interface.handle(TextInput{ U'w' }));
	click(10.0f);
	EXPECT_TRUE(first->isFocused());
	EXPECT_TRUE(interface.handle(KeyPressed{ Key::W }));
	EXPECT_TRUE(interface.handle(TextInput{ U'w' }));
	EXPECT_EQ(first->typed, U"w");
	EXPECT_EQ(first->keys.size(), 1u);

	click(30.0f);
	EXPECT_FALSE(first->isFocused());
	EXPECT_TRUE(second->isFocused());
	interface.handle(TextInput{ U'x' });
	EXPECT_EQ(first->typed, U"w");
	EXPECT_EQ(second->typed, U"x");
}

TEST_F(UiKeyboard, AClickElsewhereTakesItAway)
{
	click(10.0f);
	click(50.0f);	// the Listener takes it, but does not want the keyboard
	EXPECT_FALSE(first->isFocused());
	EXPECT_FALSE(interface.handle(KeyPressed{ Key::W }));
	click(10.0f);
	click(90.0f);	// nobody: the game
	EXPECT_FALSE(first->isFocused());
}

TEST_F(UiKeyboard, WhatTheWidgetLeavesIsForTheGame)
{
	click(10.0f);
	EXPECT_FALSE(interface.handle(KeyPressed{ Key::F1 }));
	EXPECT_FALSE(interface.handle(KeyReleased{ Key::W }));	// the game may have seen it go down
}

TEST_F(UiKeyboard, EscapeGivesTheKeyboardBack)
{
	click(10.0f);
	EXPECT_TRUE(interface.handle(KeyPressed{ Key::Escape }));
	EXPECT_FALSE(first->isFocused());
	EXPECT_FALSE(interface.handle(KeyPressed{ Key::Escape }));	// now for the game
}

TEST_F(UiKeyboard, AHiddenOneLosesTheKeyboard)
{
	click(10.0f);
	column->setVisible(false);
	EXPECT_FALSE(interface.handle(KeyPressed{ Key::W }));
	EXPECT_FALSE(first->isFocused());
}

TEST_F(UiKeyboard, TheModifiersComeWithTheKeys)
{
	interface.handle(KeyPressed{ Key::LeftControl });	// even before the click
	click(10.0f);
	interface.handle(KeyPressed{ Key::C });
	EXPECT_TRUE(first->modifiers.control);
	EXPECT_FALSE(first->modifiers.shift);
	interface.handle(KeyPressed{ Key::RightShift });
	interface.handle(KeyReleased{ Key::LeftControl });
	interface.handle(KeyPressed{ Key::C });
	EXPECT_FALSE(first->modifiers.control);
	EXPECT_TRUE(first->modifiers.shift);

	// AltGr is Control and Alt for Windows: it types characters.
	interface.handle(KeyPressed{ Key::LeftControl });
	interface.handle(KeyPressed{ Key::RightAlt });
	interface.handle(KeyPressed{ Key::C });
	EXPECT_FALSE(first->modifiers.control);

	interface.handle(WindowFocusChanged{ false });
	interface.handle(KeyPressed{ Key::C });
	EXPECT_FALSE(first->modifiers.shift);
	EXPECT_TRUE(first->isFocused());	// it finds the keyboard again when the window does
}

TEST_F(UiKeyboard, AMoveWithTheButtonDownIsADrag)
{
	interface.handle(MouseMoved{ 50.0f, 10.0f });
	EXPECT_TRUE(first->dragged.empty());
	interface.handle(MouseButtonPressed{ MouseButton::Left });
	EXPECT_FALSE(interface.handle(MouseMoved{ 60.0f, 90.0f }));	// outside too
	ASSERT_EQ(first->dragged.size(), 1u);
	EXPECT_FLOAT_EQ(first->dragged[0].y, 90.0f);
	interface.handle(MouseButtonReleased{ MouseButton::Left });
	interface.handle(MouseMoved{ 50.0f, 10.0f });
	EXPECT_EQ(first->dragged.size(), 1u);
}

TEST_F(UiKeyboard, TheWheelIsForTheWidgetUnderTheMouse)
{
	EXPECT_FALSE(interface.handle(MouseWheel{ 1.0f }));
	interface.handle(MouseMoved{ 50.0f, 30.0f });
	EXPECT_TRUE(interface.handle(MouseWheel{ -2.0f }));
	EXPECT_FLOAT_EQ(second->notches, -2.0f);
	EXPECT_FLOAT_EQ(first->notches, 0.0f);
	second->takesWheel = false;
	EXPECT_FALSE(interface.handle(MouseWheel{ 1.0f }));	// nor do its parents take it
}

TEST_F(UiKeyboard, TheCursorIsTheOneOfTheWidget)
{
	using lattice::platform::Cursor;
	EXPECT_EQ(interface.cursor(), Cursor::Arrow);
	interface.handle(MouseMoved{ 50.0f, 10.0f });
	EXPECT_EQ(interface.cursor(), Cursor::Text);
	interface.handle(MouseButtonPressed{ MouseButton::Left });
	interface.handle(MouseMoved{ 50.0f, 90.0f });
	EXPECT_EQ(interface.cursor(), Cursor::Text);	// it still holds the mouse
	interface.handle(MouseButtonReleased{ MouseButton::Left });
	EXPECT_EQ(interface.cursor(), Cursor::Arrow);
}

TEST(UiPanelMouse, APanelStopsTheWheel)
{
	Interface interface;
	interface.root().addChild<Panel>(Vec4(1.0f, 1.0f, 1.0f, 1.0f));
	interface.arrange({ 100.0f, 100.0f });
	interface.handle(MouseMoved{ 50.0f, 50.0f });
	EXPECT_TRUE(interface.handle(MouseWheel{ 1.0f }));
}

TEST(UiWidgetClip, AClippedOneCutsItselfAndItsChildren)
{
	Interface interface;
	auto& panel = interface.root().addChild<Column>().addChild<Panel>(Vec4(1.0f, 0.0f, 0.0f, 1.0f));
	panel.addChild<lattice::tests::FixedWidget>(30.0f, 20.0f);
	panel.setClipped(true);
	interface.root().addChild<Panel>(Vec4(0.0f, 1.0f, 0.0f, 1.0f));
	interface.arrange({ 100.0f, 100.0f });
	lattice::ui::DrawList list;
	lattice::ui::GlyphAtlas atlas{ 64 };
	list.begin({ 100.0f, 100.0f });
	interface.draw({ list, atlas });
	ASSERT_EQ(list.commands().size(), 2u);
	lattice::tests::expectRect(list.commands()[0].clip, { 0.0f, 0.0f, 100.0f, 20.0f });
	lattice::tests::expectRect(list.commands()[1].clip, { 0.0f, 0.0f, 100.0f, 100.0f });	// given back
}
