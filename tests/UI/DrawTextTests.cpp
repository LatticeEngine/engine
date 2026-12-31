#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <optional>
#include <string_view>

#include "Math/Vector.h"
#include "UI/DrawList.h"
#include "UI/Font.h"
#include "UI/GlyphAtlas.h"

// ADR-0029, section 7: a text is one rectangle for each letter, which shows its place in the atlas. No GPU needed.

namespace {
	using lattice::math::Vec2;
	using lattice::math::Vec4;
	using lattice::ui::DrawList;
	using lattice::ui::Font;
	using lattice::ui::Glyph;
	using lattice::ui::GlyphAtlas;
	using lattice::ui::Rect;
	using lattice::ui::Vertex;

	constexpr float kSize = 32.0f;
	const Vec4 kWhite(1.0f, 1.0f, 1.0f, 1.0f);

	class UiDrawText : public testing::Test {
	protected:
		void SetUp() override
		{
			font = Font::load(LATTICE_ROBOTO);
			ASSERT_TRUE(font.has_value());
			list.begin(Vec2(800.0f, 600.0f));
		}

		float add(std::string_view text, const Vec2& position = Vec2(0.0f, 0.0f), const Vec4& color = kWhite)
		{
			return list.addText(atlas, *font, text, position, kSize, color);
		}
		[[nodiscard]] std::size_t letters() const { return list.vertices().size() / 4; }

		// Where a letter is, and what it shows of the atlas: its first corner is at the top left, its third one at the bottom right.
		[[nodiscard]] Rect onScreen(std::size_t letter) const
		{
			const Vec2 from = list.vertices().at(letter * 4).position;
			const Vec2 to = list.vertices().at(letter * 4 + 2).position;
			return { from.x, from.y, to.x - from.x, to.y - from.y };
		}
		[[nodiscard]] Rect inAtlas(std::size_t letter) const
		{
			const Vec2 from = list.vertices().at(letter * 4).imagePosition;
			const Vec2 to = list.vertices().at(letter * 4 + 2).imagePosition;
			return { from.x, from.y, to.x - from.x, to.y - from.y };
		}

		std::optional<Font> font;
		GlyphAtlas atlas{ 256 };
		DrawList list;
	};
}

TEST_F(UiDrawText, ALetterShowsItsPlaceInTheAtlas)
{
	add("R", Vec2(100.0f, 50.0f));
	ASSERT_EQ(letters(), 1u);
	ASSERT_EQ(list.indices().size(), 6u);
	const Glyph glyph = atlas.glyph(*font, U'R', kSize);
	EXPECT_EQ(inAtlas(0), glyph.place);
	// The other two corners.
	EXPECT_EQ(list.vertices()[1].imagePosition.x, glyph.place.x + glyph.place.width);
	EXPECT_EQ(list.vertices()[1].imagePosition.y, glyph.place.y);
	EXPECT_EQ(list.vertices()[3].imagePosition.x, glyph.place.x);
	EXPECT_EQ(list.vertices()[3].imagePosition.y, glyph.place.y + glyph.place.height);
}

TEST_F(UiDrawText, ALetterIsBelowThePosition)
{
	add("R", Vec2(100.0f, 50.0f));
	ASSERT_EQ(letters(), 1u);
	const Glyph glyph = atlas.glyph(*font, U'R', kSize);
	const float baseline = std::round(50.0f + font->ascent(kSize));
	EXPECT_EQ(onScreen(0), (Rect{ 100.0f + glyph.offset.x, baseline + glyph.offset.y, glyph.place.width, glyph.place.height }));
	EXPECT_GT(onScreen(0).y, 50.0f);
}

TEST_F(UiDrawText, ThePenMovesAfterEachLetter)
{
	const float width = add("no", Vec2(100.0f, 50.0f));
	ASSERT_EQ(letters(), 2u);
	const Glyph second = atlas.glyph(*font, U'o', kSize);
	EXPECT_EQ(onScreen(1).x, std::round(100.0f + font->advance(U'n', kSize) + font->kerning(U'n', U'o', kSize)) + second.offset.x);
	EXPECT_FLOAT_EQ(width, font->advance(U'n', kSize) + font->kerning(U'n', U'o', kSize) + font->advance(U'o', kSize));
}

TEST_F(UiDrawText, SomeLettersComeCloser)
{
	const float together = add("AV");
	EXPECT_FLOAT_EQ(together, font->advance(U'A', kSize) + font->advance(U'V', kSize) + font->kerning(U'A', U'V', kSize));
	EXPECT_LT(together, add("A") + add("V"));
}

TEST_F(UiDrawText, AnAccentIsOneLetter)
{
	EXPECT_FLOAT_EQ(add("\xC3\xA9"), font->advance(U'\u00E9', kSize));
	ASSERT_EQ(letters(), 1u);
	EXPECT_EQ(inAtlas(0), atlas.glyph(*font, U'\u00E9', kSize).place);
}

TEST_F(UiDrawText, ASpaceMovesThePenAndShowsNothing)
{
	const float width = add("a b");
	EXPECT_EQ(letters(), 2u);
	EXPECT_GT(width, font->advance(U'a', kSize) + font->advance(U'b', kSize) + 5.0f);
}

// What a widget asks for and what is drawn must agree.
TEST_F(UiDrawText, ItReturnsTheWidthOfTheFont)
{
	for (const std::string_view text : { "60 FPS", "AVATAR", "\xC3\xA9t\xC3\xA9", "" })
		EXPECT_FLOAT_EQ(add(text), font->width(text, kSize)) << text;
}

TEST_F(UiDrawText, AnEmptyTextAddsNothing)
{
	EXPECT_EQ(add(""), 0.0f);
	EXPECT_EQ(letters(), 0u);
	EXPECT_TRUE(list.commands().empty());
}

// Between two pixels, a letter would be blurred.
TEST_F(UiDrawText, TheLettersAreOnWholePixels)
{
	add("Lattice, 60 FPS", Vec2(10.3f, 20.7f));
	ASSERT_GT(letters(), 10u);
	for (const Vertex& vertex : list.vertices()) {
		EXPECT_EQ(vertex.position.x, std::round(vertex.position.x));
		EXPECT_EQ(vertex.position.y, std::round(vertex.position.y));
	}
}

TEST_F(UiDrawText, TheColorIsMultipliedByItsAlpha)
{
	add("R", Vec2(0.0f, 0.0f), Vec4(1.0f, 0.5f, 0.0f, 0.5f));
	ASSERT_EQ(letters(), 1u);
	EXPECT_EQ(list.vertices()[2].color, Vec4(0.5f, 0.25f, 0.0f, 0.5f));
}

// A rectangle of one colour shows the first pixel of the atlas, which is full: a panel and its text are one draw.
TEST_F(UiDrawText, APanelAndItsTextAreDrawnTogether)
{
	list.addRect({ 0.0f, 0.0f, 200.0f, 50.0f }, kWhite);
	add("Lattice");
	EXPECT_EQ(list.commands().size(), 1u);
	for (std::size_t corner = 0; corner < 4; ++corner) {
		EXPECT_EQ(list.vertices()[corner].imagePosition.x, 0.5f);
		EXPECT_EQ(list.vertices()[corner].imagePosition.y, 0.5f);
	}
}

// What cannot be seen is not added, but the text is as wide.
TEST_F(UiDrawText, LettersOutsideTheClipAreNotAdded)
{
	const float width = add("Lattice");
	list.begin(Vec2(800.0f, 600.0f));
	list.pushClip({ 0.0f, 0.0f, 20.0f, 100.0f });
	EXPECT_EQ(add("Lattice"), width);
	EXPECT_GE(letters(), 1u);
	EXPECT_LE(letters(), 2u);
}

// A name read from a damaged file.
TEST_F(UiDrawText, BytesThatAreNotUtf8AreShown)
{
	add("a\xFF" "b");
	ASSERT_EQ(letters(), 3u);
	EXPECT_EQ(inAtlas(1), atlas.glyph(*font, U'\uFFFD', kSize).place);
}
