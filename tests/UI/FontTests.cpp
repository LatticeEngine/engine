#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "IO/File.h"
#include "Logging/Logger.h"
#include "UI/Font.h"

// ADR-0029, section 7: the letters of the interface, from the font shipped with the engine. No GPU needed.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::ui::Font;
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

	// Opening a font: what goes wrong is in errors.
	class UiFontFile : public testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(_errors));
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
	private:
		std::vector<std::string> _errors;
		Level _previousLevel{};
	};

	// Roboto, opened once for each test.
	class UiFont : public testing::Test {
	protected:
		void SetUp() override
		{
			font = Font::load(LATTICE_ROBOTO);
			ASSERT_TRUE(font.has_value());
		}
		std::optional<Font> font;
	};

	// At this size, one pixel is one unit of Roboto: the numbers below are those of the file.
	constexpr float kUnits = 2048.0f;
	constexpr char32_t kChinese = U'\u4E2D';	// Roboto does not have it

	int at(const GlyphImage& image, std::uint32_t x, std::uint32_t y)
	{
		return std::to_integer<int>(image.coverage.at(static_cast<std::size_t>(y) * image.width + x));
	}
}

TEST_F(UiFontFile, AFontIsOpened)
{
	EXPECT_TRUE(Font::load(LATTICE_ROBOTO).has_value());
	EXPECT_TRUE(errors().empty());
}

TEST_F(UiFontFile, AMissingFileIsAnError)
{
	EXPECT_FALSE(Font::load("nowhere/none.ttf").has_value());
	ASSERT_EQ(errors().size(), 1u);
	EXPECT_NE(errors()[0].find("none.ttf"), std::string::npos) << errors()[0];
}

TEST_F(UiFontFile, WhatIsNotAFontIsAnError)
{
	EXPECT_FALSE(Font::fromMemory(std::vector<std::byte>(100, std::byte{ 'x' }), "text.ttf").has_value());
	ASSERT_EQ(errors().size(), 1u);
	EXPECT_NE(errors()[0].find("text.ttf"), std::string::npos) << errors()[0];
}

// The reader looks at the start of the file without asking for its size.
TEST_F(UiFontFile, AFileTooShortIsAnError)
{
	EXPECT_FALSE(Font::fromMemory({}, "empty.ttf").has_value());
	EXPECT_FALSE(Font::fromMemory({ std::byte{ 0 }, std::byte{ 1 }, std::byte{ 0 }, std::byte{ 0 } }, "start.ttf").has_value());	// as a real one
	EXPECT_EQ(errors().size(), 2u);
}

// It keeps the bytes: those given can go.
TEST_F(UiFontFile, AFontCanMove)
{
	std::optional<std::vector<std::byte>> file = lattice::io::readFile(LATTICE_ROBOTO);
	ASSERT_TRUE(file.has_value());
	std::optional<Font> first = Font::fromMemory(std::move(*file), "Roboto");
	file.reset();
	ASSERT_TRUE(first.has_value());
	const Font second = std::move(*first);
	first.reset();
	EXPECT_FLOAT_EQ(second.advance(U'A', kUnits), 1336.0f);
}

TEST_F(UiFont, ALineHasRoomForItsLetters)
{
	EXPECT_FLOAT_EQ(font->ascent(kUnits), 2146.0f);
	EXPECT_FLOAT_EQ(font->lineHeight(kUnits), 2146.0f + 555.0f);	// and what goes below the baseline
}

TEST_F(UiFont, EachLetterHasItsAdvance)
{
	EXPECT_FLOAT_EQ(font->advance(U'A', kUnits), 1336.0f);
	EXPECT_FLOAT_EQ(font->advance(U'i', kUnits), 497.0f);
	EXPECT_FLOAT_EQ(font->advance(U'W', kUnits), 1817.0f);
	EXPECT_FLOAT_EQ(font->advance(U' ', kUnits), 507.0f);
	EXPECT_FLOAT_EQ(font->advance(U'1', kUnits), font->advance(U'8', kUnits));	// a number that changes does not move
}

TEST_F(UiFont, ASizeTwiceAsLargeIsTwiceAsLarge)
{
	EXPECT_FLOAT_EQ(font->advance(U'A', 32.0f), 2.0f * font->advance(U'A', 16.0f));
	EXPECT_FLOAT_EQ(font->ascent(32.0f), 2.0f * font->ascent(16.0f));
	EXPECT_FLOAT_EQ(font->lineHeight(32.0f), 2.0f * font->lineHeight(16.0f));
	EXPECT_FLOAT_EQ(font->kerning(U'A', U'V', 32.0f), 2.0f * font->kerning(U'A', U'V', 16.0f));
}

TEST_F(UiFont, SomeLettersComeCloser)
{
	EXPECT_FLOAT_EQ(font->kerning(U'A', U'V', kUnits), -87.0f);
	EXPECT_FLOAT_EQ(font->kerning(U'n', U'n', kUnits), 0.0f);
}

// Two bars, on the baseline.
TEST_F(UiFont, ATextIsAsWideAsItsLettersTogether)
{
	EXPECT_FLOAT_EQ(font->width("", 32.0f), 0.0f);
	EXPECT_FLOAT_EQ(font->width("n", 32.0f), font->advance(U'n', 32.0f));
	EXPECT_FLOAT_EQ(font->width("no", 32.0f), font->advance(U'n', 32.0f) + font->kerning(U'n', U'o', 32.0f) + font->advance(U'o', 32.0f));
	EXPECT_FLOAT_EQ(font->width("AV", 32.0f), font->advance(U'A', 32.0f) + font->kerning(U'A', U'V', 32.0f) + font->advance(U'V', 32.0f));
	EXPECT_FLOAT_EQ(font->width("\xC3\xA9", 32.0f), font->advance(U'\u00E9', 32.0f));	// one letter of 2 bytes
}

TEST_F(UiFont, ALetterStandsOnTheBaseline)
{
	const GlyphImage letter = font->draw(U'L', 64.0f);
	ASSERT_GT(letter.width, 0u);
	ASSERT_EQ(letter.coverage.size(), static_cast<std::size_t>(letter.width) * letter.height);
	EXPECT_EQ(letter.y + static_cast<std::int32_t>(letter.height), 0);
	EXPECT_NEAR(static_cast<double>(letter.height), 1456.0 / 2048.0 * 64.0, 1.0);
	EXPECT_NEAR(static_cast<double>(letter.width), (1052.0 - 169.0) / 2048.0 * 64.0, 2.0);
	EXPECT_EQ(letter.x, 5);	// 169 / 2048 * 64 = 5.3
}

TEST_F(UiFont, TheRowsGoFromTopToBottom)
{
	const GlyphImage letter = font->draw(U'L', 64.0f);
	ASSERT_GT(letter.width, 10u);
	EXPECT_EQ(at(letter, 3, 5), 255);								// the bar that stands on the left
	EXPECT_EQ(at(letter, letter.width - 5, 5), 0);					// nothing at the top right
	EXPECT_EQ(at(letter, letter.width - 5, letter.height - 3), 255);	// the bar at the bottom
}

// What makes a letter look smooth: a pixel that it covers in part.
TEST_F(UiFont, TheSidesAreSmooth)
{
	int partly = 0;
	for (const std::byte value : font->draw(U'O', 32.0f).coverage)
		partly += value != std::byte{ 0 } && value != std::byte{ 255 } ? 1 : 0;
	EXPECT_GT(partly, 20);
}

TEST_F(UiFont, SomeLettersGoBelowTheBaseline)
{
	const GlyphImage letter = font->draw(U'g', 64.0f);
	EXPECT_NEAR(static_cast<double>(letter.y + static_cast<std::int32_t>(letter.height)), 426.0 / 2048.0 * 64.0, 1.0);
}

TEST_F(UiFont, AnAccentGoesHigher)
{
	const GlyphImage without = font->draw(U'e', 64.0f);
	const GlyphImage with = font->draw(U'\u00E9', 64.0f);
	EXPECT_LT(with.y, without.y - 8);
	EXPECT_GT(with.height, without.height + 8);
}

TEST_F(UiFont, ASpaceShowsNothing)
{
	const GlyphImage space = font->draw(U' ', 64.0f);
	EXPECT_EQ(space.width, 0u);
	EXPECT_EQ(space.height, 0u);
	EXPECT_TRUE(space.coverage.empty());
}

TEST_F(UiFont, ACharacterThatItDoesNotHaveIsABox)
{
	const GlyphImage box = font->draw(kChinese, 64.0f);
	EXPECT_GT(box.width, 0u);
	EXPECT_EQ(box.coverage, font->draw(U'\U0001F600', 64.0f).coverage);	// the same for all of them
	EXPECT_FLOAT_EQ(font->advance(kChinese, kUnits), 908.0f);
}
