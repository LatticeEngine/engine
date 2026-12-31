#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "UI/Font.h"
#include "UI/GlyphAtlas.h"

// ADR-0029, section 7: each letter is drawn once, and kept in one image. No GPU needed.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::ui::Font;
	using lattice::ui::Glyph;
	using lattice::ui::GlyphAtlas;
	using lattice::ui::GlyphImage;

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category /*category*/, std::string_view msg, std::string_view) override
		{
			if (level >= Level::Error)
				_errors.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
	};

	class UiGlyphAtlas : public testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(_errors));
			font = Font::load(LATTICE_ROBOTO);
			ASSERT_TRUE(font.has_value());
		}
		void TearDown() override
		{
			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}
		const std::vector<std::string>& errors()
		{
			Logger::getInstance().flush();
			return _errors;
		}

		std::optional<Font> font;
	private:
		std::vector<std::string> _errors;
		Level _previousLevel{};
	};

	// The pixels of the atlas where a letter is.
	std::vector<std::byte> pixelsOf(const GlyphAtlas& atlas, const Glyph& glyph)
	{
		std::vector<std::byte> pixels;
		const auto left = static_cast<std::size_t>(glyph.place.x);
		const auto top = static_cast<std::size_t>(glyph.place.y);
		for (std::size_t y = top; y < top + static_cast<std::size_t>(glyph.place.height); ++y)
			for (std::size_t x = left; x < left + static_cast<std::size_t>(glyph.place.width); ++x)
				pixels.push_back(atlas.coverage()[y * atlas.size() + x]);
		return pixels;
	}

	void expectSame(const Glyph& a, const Glyph& b)
	{
		EXPECT_EQ(a.place, b.place);
		EXPECT_EQ(a.offset.x, b.offset.x);
		EXPECT_EQ(a.offset.y, b.offset.y);
	}
}

// For the rectangles of one colour.
TEST_F(UiGlyphAtlas, TheFirstPixelIsFull)
{
	const GlyphAtlas atlas(64);
	EXPECT_EQ(atlas.size(), 64u);
	ASSERT_EQ(atlas.coverage().size(), 64u * 64u);
	EXPECT_EQ(atlas.coverage()[0], std::byte{ 255 });
	EXPECT_EQ(std::ranges::count(atlas.coverage(), std::byte{ 0 }), 64 * 64 - 1);
}

TEST_F(UiGlyphAtlas, ALetterIsInTheImage)
{
	GlyphAtlas atlas(128);
	const Glyph glyph = atlas.glyph(*font, U'R', 32.0f);
	const GlyphImage image = font->draw(U'R', 32.0f);
	EXPECT_EQ(glyph.place.width, static_cast<float>(image.width));
	EXPECT_EQ(glyph.place.height, static_cast<float>(image.height));
	EXPECT_EQ(glyph.offset.x, static_cast<float>(image.x));
	EXPECT_EQ(glyph.offset.y, static_cast<float>(image.y));
	EXPECT_EQ(pixelsOf(atlas, glyph), image.coverage);
	EXPECT_EQ(atlas.coverage()[0], std::byte{ 255 });
}

TEST_F(UiGlyphAtlas, ALetterIsDrawnOnce)
{
	GlyphAtlas atlas(128);
	const std::uint64_t before = atlas.version();
	EXPECT_NE(before, 0u);
	const Glyph first = atlas.glyph(*font, U'a', 16.0f);
	const std::uint64_t after = atlas.version();
	EXPECT_NE(after, before);	// the image has changed
	expectSame(atlas.glyph(*font, U'a', 16.0f), first);
	EXPECT_EQ(atlas.version(), after);
}

TEST_F(UiGlyphAtlas, EachSizeHasItsImage)
{
	GlyphAtlas atlas(128);
	const Glyph small = atlas.glyph(*font, U'a', 16.0f);
	const Glyph large = atlas.glyph(*font, U'a', 32.0f);
	EXPECT_GT(large.place.width, small.place.width);
	EXPECT_EQ(pixelsOf(atlas, small), font->draw(U'a', 16.0f).coverage);
	EXPECT_EQ(pixelsOf(atlas, large), font->draw(U'a', 32.0f).coverage);
}

TEST_F(UiGlyphAtlas, EachFontHasItsImage)
{
	const std::optional<Font> other = Font::load(LATTICE_ROBOTO);
	ASSERT_TRUE(other.has_value());
	GlyphAtlas atlas(128);
	EXPECT_NE(atlas.glyph(*font, U'a', 16.0f).place, atlas.glyph(*other, U'a', 16.0f).place);
}

TEST_F(UiGlyphAtlas, ASpaceTakesNoRoom)
{
	GlyphAtlas atlas(128);
	const std::uint64_t before = atlas.version();
	EXPECT_TRUE(atlas.glyph(*font, U' ', 16.0f).place.isEmpty());
	EXPECT_EQ(atlas.version(), before);
	EXPECT_TRUE(errors().empty());
}

// The letters of a text in English and in French: none has written over another one.
TEST_F(UiGlyphAtlas, ManyLettersFit)
{
	GlyphAtlas atlas(256);
	std::u32string letters = U"\u00E9\u00E8\u00EA\u00E0\u00E7\u00F9\u00EE\u0153\u20AC";
	for (char32_t letter = U'!'; letter <= U'~'; ++letter)
		letters.push_back(letter);
	std::vector<Glyph> glyphs;
	for (const char32_t letter : letters)
		glyphs.push_back(atlas.glyph(*font, letter, 16.0f));
	int wrong = 0;
	for (std::size_t i = 0; i < letters.size(); ++i)
		wrong += pixelsOf(atlas, glyphs[i]) == font->draw(letters[i], 16.0f).coverage ? 0 : 1;
	EXPECT_EQ(wrong, 0);
	EXPECT_TRUE(errors().empty());
}

// An image that is too small: the letters that are in it stay, the others show nothing.
TEST_F(UiGlyphAtlas, WhenItIsFullTheNewLettersShowNothing)
{
	GlyphAtlas atlas(32);
	const Glyph first = atlas.glyph(*font, U'A', 20.0f);
	EXPECT_FALSE(first.place.isEmpty());
	for (char32_t letter = U'B'; letter <= U'Z'; ++letter)
		(void)atlas.glyph(*font, letter, 20.0f);
	const std::uint64_t full = atlas.version();
	EXPECT_TRUE(atlas.glyph(*font, U'W', 20.0f).place.isEmpty());
	expectSame(atlas.glyph(*font, U'A', 20.0f), first);
	EXPECT_EQ(pixelsOf(atlas, first), font->draw(U'A', 20.0f).coverage);
	EXPECT_EQ(atlas.version(), full);
	EXPECT_EQ(errors().size(), 1u);	// said once, not once per letter
}
