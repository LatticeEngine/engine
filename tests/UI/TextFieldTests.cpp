#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

#include "Platform/Event.h"
#include "Platform/Platform.h"
#include "Support/PrivateClipboard.h"
#include "UI/DrawList.h"
#include "UI/Font.h"
#include "UI/GlyphAtlas.h"
#include "UI/Interface.h"
#include "UI/Stack.h"
#include "UI/TestKeyboard.h"
#include "UI/TestWidgets.h"
#include "UI/TextField.h"

// ADR-0029, section 7: a line of text that is typed. No window needed.

namespace {
	using lattice::platform::Key;
	using lattice::platform::KeyPressed;
	using lattice::platform::MouseButton;
	using lattice::platform::MouseButtonPressed;
	using lattice::platform::MouseButtonReleased;
	using lattice::platform::MouseMoved;
	using lattice::platform::TextInput;
	using lattice::ui::DrawList;
	using lattice::ui::Font;
	using lattice::ui::GlyphAtlas;
	using lattice::ui::Interface;
	using lattice::ui::TextField;

	class UiTextField : public testing::Test {
	protected:
		void SetUp() override
		{
			font = Font::load(LATTICE_ROBOTO);
			ASSERT_TRUE(font.has_value());
			field = &interface.root().addChild<lattice::ui::Column>().addChild<TextField>(*font, "Search", [this](const std::string& text) { changes.push_back(text); });
			interface.arrange({ 100.0f, 100.0f });
		}

		void click(float x)
		{
			interface.handle(MouseMoved{ x, 10.0f });
			interface.handle(MouseButtonPressed{ MouseButton::Left });
			interface.handle(MouseButtonReleased{ MouseButton::Left });
		}
		void type(std::u32string_view text)
		{
			for (const char32_t character : text)
				EXPECT_TRUE(interface.handle(TextInput{ character }));
		}
		void press(Key key, int times = 1)
		{
			for (int i = 0; i < times; ++i)
				EXPECT_TRUE(interface.handle(KeyPressed{ key }));
		}
		void draw()
		{
			list.begin({ 100.0f, 100.0f });
			interface.draw({ list, atlas });
		}

		std::optional<Font> font;
		Interface interface;
		TextField* field = nullptr;
		std::vector<std::string> changes;
		DrawList list;
		GlyphAtlas atlas{ 256 };
	};
}

TEST_F(UiTextField, WhatIsTypedIsTheText)
{
	click(10.0f);
	type(U"\u00E9t\u00E9");
	EXPECT_EQ(field->text(), "\xC3\xA9t\xC3\xA9");
	EXPECT_EQ(changes, (std::vector<std::string>{ "\xC3\xA9", "\xC3\xA9t", "\xC3\xA9t\xC3\xA9" }));
}

TEST_F(UiTextField, TheKeysMoveAndRemoveWholeCharacters)
{
	click(10.0f);
	type(U"a\u00E9\u20AC");
	press(Key::Left);
	type(U"b");
	EXPECT_EQ(field->text(), "a\xC3\xA9" "b\xE2\x82\xAC");
	press(Key::Backspace, 2);
	EXPECT_EQ(field->text(), "a\xE2\x82\xAC");
	press(Key::Delete);
	EXPECT_EQ(field->text(), "a");
	press(Key::Home);
	type(U"0");
	press(Key::End);
	type(U"9");
	EXPECT_EQ(field->text(), "0a9");
}

TEST_F(UiTextField, NothingHappensPastTheEnds)
{
	click(10.0f);
	press(Key::Backspace);
	press(Key::Delete);
	press(Key::Left);
	press(Key::Right);
	EXPECT_TRUE(changes.empty());
	type(U"a");
	press(Key::Right, 3);
	press(Key::Delete);
	EXPECT_EQ(changes.size(), 1u);
	EXPECT_EQ(field->text(), "a");
}

// The game does not hear of what is typed, but the shortcuts of the program still work.
TEST_F(UiTextField, ItTakesTheKeysButNotTheFunctionKeys)
{
	click(10.0f);
	EXPECT_TRUE(interface.handle(KeyPressed{ Key::Num1 }));
	EXPECT_FALSE(interface.handle(KeyPressed{ Key::F1 }));
	EXPECT_TRUE(interface.handle(KeyPressed{ Key::Escape }));
	EXPECT_FALSE(field->isFocused());
	EXPECT_FALSE(interface.handle(KeyPressed{ Key::Num1 }));
}

TEST_F(UiTextField, SetTextIsNotAChangeByTheUser)
{
	field->setText("one");
	EXPECT_TRUE(changes.empty());
	EXPECT_EQ(field->text(), "one");
}

TEST_F(UiTextField, AClickPutsTheCaretBetweenTwoCharacters)
{
	field->setText("mmmm");
	const float letter = font->width("m", 16.0f);
	click(field->rect().x + 6.0f + letter * 1.9f);
	type(U"|");
	EXPECT_EQ(field->text(), "mm|mm");
	click(field->rect().x + field->rect().width - 2.0f);
	type(U"|");
	EXPECT_EQ(field->text(), "mm|mm|");
	click(field->rect().x + 1.0f);
	type(U"|");
	EXPECT_EQ(field->text(), "|mm|mm|");
}

TEST_F(UiTextField, TheHintIsSeenUntilSomethingIsTyped)
{
	draw();
	EXPECT_EQ(list.vertices().size(), (1u + 6u) * 4u);	// the background and "Search"
	click(10.0f);
	type(U"a");
	draw();
	EXPECT_EQ(list.vertices().size(), (1u + 1u + 1u + 1u) * 4u);	// the background, the line of the focus, "a" and the caret
}

// The caret is the last rectangle.
TEST_F(UiTextField, TheCaretIsAlwaysSeen)
{
	click(10.0f);
	type(U"a text that is much longer than the field");
	const auto caret = [this] {
		draw();
		return lattice::tests::drawnRect(list, list.vertices().size() / 4 - 1);
	};
	EXPECT_LE(caret().x, field->rect().x + field->rect().width - 6.0f);
	EXPECT_GE(caret().x, field->rect().x + field->rect().width - 12.0f);	// at the right side
	press(Key::Home);
	EXPECT_FLOAT_EQ(caret().x, field->rect().x + 6.0f);
}

TEST_F(UiTextField, ControlVPastesOnOneLine)
{
	const lattice::tests::PrivateClipboard clipboard;
	if (!clipboard.isReady())
		GTEST_SKIP() << "no private clipboard in this session";
	ASSERT_TRUE(lattice::platform::setClipboardText("two\nlines"));
	click(10.0f);
	type(U"<>");
	press(Key::Left);
	EXPECT_TRUE(lattice::tests::pressWithControl(interface, "V"));
	EXPECT_EQ(field->text(), "<two lines>");
}
