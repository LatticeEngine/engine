#include <gtest/gtest.h>

#include <cmath>
#include <optional>

#include "Math/Vector.h"
#include "UI/Canvas.h"
#include "UI/DrawList.h"
#include "UI/Font.h"
#include "UI/GlyphAtlas.h"
#include "UI/Panel.h"
#include "UI/Stack.h"
#include "UI/TestWidgets.h"
#include "UI/Text.h"

// ADR-0029, section 7: a widget that shows a line of text. No GPU needed.

namespace {
	using lattice::math::Vec2;
	using lattice::math::Vec4;
	using lattice::tests::drawnRect;
	using lattice::tests::expectSize;
	using lattice::ui::Canvas;
	using lattice::ui::DrawList;
	using lattice::ui::Font;
	using lattice::ui::GlyphAtlas;
	using lattice::ui::Panel;
	using lattice::ui::Rect;
	using lattice::ui::Row;
	using lattice::ui::Text;
	using lattice::ui::TextStyle;
	using lattice::ui::Widget;

	const Vec4 kRed(1.0f, 0.0f, 0.0f, 1.0f);

	class UiText : public testing::Test {
	protected:
		void SetUp() override
		{
			font = Font::load(LATTICE_ROBOTO);
			ASSERT_TRUE(font.has_value());
			list.begin(Vec2(800.0f, 600.0f));
		}

		void drawIn(Widget& root, const Rect& place)
		{
			root.measure();
			root.arrange(place);
			root.draw(canvas);
		}
		[[nodiscard]] std::size_t letters() const { return list.vertices().size() / 4; }

		std::optional<Font> font;
		DrawList list;
		GlyphAtlas atlas{ 256 };
		Canvas canvas{ list, atlas };
	};
}

TEST_F(UiText, WouldLikeTheRoomOfItsLetters)
{
	Text text(*font, "60 FPS", { .size = 20.0f });
	expectSize(text.measure(), font->width("60 FPS", 20.0f), font->lineHeight(20.0f));
}

TEST_F(UiText, AnEmptyOneKeepsTheHeightOfALine)
{
	Text text(*font, "");
	expectSize(text.measure(), 0.0f, font->lineHeight(TextStyle{}.size));
	drawIn(text, { 0.0f, 0.0f, 100.0f, 20.0f });
	EXPECT_EQ(letters(), 0u);
}

TEST_F(UiText, ItsTextCanChange)
{
	Text text(*font, "9 FPS");
	text.measure();
	text.setText("120 FPS");
	EXPECT_EQ(text.text(), "120 FPS");
	EXPECT_FLOAT_EQ(text.measure().x, font->width("120 FPS", TextStyle{}.size));
}

TEST_F(UiText, DrawsItsLettersInItsColor)
{
	Text text(*font, "abc", { .size = 20.0f, .color = kRed });
	drawIn(text, { 0.0f, 0.0f, 100.0f, 30.0f });
	ASSERT_EQ(letters(), 3u);
	EXPECT_FLOAT_EQ(list.vertices()[0].color.x, 1.0f);
	EXPECT_FLOAT_EQ(list.vertices()[0].color.y, 0.0f);
}

// The same letter as DrawList::addText puts there.
TEST_F(UiText, StartsOnTheLeftOfItsPlace)
{
	Text text(*font, "H", { .size = 20.0f });
	drawIn(text, { 40.0f, 50.0f, 300.0f, font->lineHeight(20.0f) });
	list.addText(atlas, *font, "H", { 40.0f, 50.0f }, 20.0f, kRed);
	ASSERT_EQ(letters(), 2u);
	EXPECT_EQ(drawnRect(list, 0), drawnRect(list, 1));
}

TEST_F(UiText, IsInTheMiddleOfTheHeight)
{
	const float line = font->lineHeight(20.0f);
	Text text(*font, "H", { .size = 20.0f });
	drawIn(text, { 40.0f, 50.0f, 300.0f, line + 60.0f });
	list.addText(atlas, *font, "H", { 40.0f, 80.0f }, 20.0f, kRed);
	ASSERT_EQ(letters(), 2u);
	EXPECT_EQ(drawnRect(list, 0), drawnRect(list, 1));
}

// The panel of the sandbox in three widgets, drawn at once by the GPU.
TEST_F(UiText, APanelWithTwoTexts)
{
	Panel panel(kRed);
	Row& row = panel.addChild<Row>(lattice::ui::StackSpace{ .padding = 8.0f, .between = 10.0f });
	row.addChild<Text>(*font, "I");
	const Text& second = row.addChild<Text>(*font, "H");
	const Vec2 size = panel.measure();
	drawIn(panel, { 0.0f, 0.0f, size.x, size.y });
	ASSERT_EQ(letters(), 3u);	// the panel first
	EXPECT_EQ(list.commands().size(), 1u);
	EXPECT_FLOAT_EQ(second.rect().x, 18.0f + font->width("I", TextStyle{}.size));
	EXPECT_GE(drawnRect(list, 2).x, std::floor(second.rect().x));
}
