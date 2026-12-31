#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <string_view>

#include "Text/Utf8.h"

// ADR-0029, section 7: the text of an interface is UTF-8, with accents.

namespace {
	using lattice::text::appendCharacter;
	using lattice::text::kReplacementCharacter;
	using lattice::text::takeCharacter;

	// Every character of text. Stops if one takes no byte: the loop would never end.
	std::u32string read(std::string_view text)
	{
		std::u32string characters;
		while (!text.empty()) {
			const std::size_t before = text.size();
			characters.push_back(takeCharacter(text));
			if (text.size() >= before) {
				ADD_FAILURE() << "nothing was taken";
				break;
			}
		}
		return characters;
	}

	// The bytes of a character, as the standard writes them.
	std::string write(char32_t number)
	{
		const auto byte = [](char32_t value) { return static_cast<char>(static_cast<unsigned char>(value)); };
		if (number < 0x80)
			return { byte(number) };
		if (number < 0x800)
			return { byte(0xC0 | (number >> 6)), byte(0x80 | (number & 0x3F)) };
		if (number < 0x10000)
			return { byte(0xE0 | (number >> 12)), byte(0x80 | ((number >> 6) & 0x3F)), byte(0x80 | (number & 0x3F)) };
		return { byte(0xF0 | (number >> 18)), byte(0x80 | ((number >> 12) & 0x3F)), byte(0x80 | ((number >> 6) & 0x3F)), byte(0x80 | (number & 0x3F)) };
	}

	constexpr char32_t kBad = kReplacementCharacter;
}

TEST(TextUtf8, OneByteForEnglish)
{
	EXPECT_EQ(read("FPS: 60"), U"FPS: 60");
	EXPECT_EQ(read(""), U"");
}

TEST(TextUtf8, TwoBytesForAnAccent)
{
	EXPECT_EQ(read("\xC3\xA9"), U"\u00E9");			// e with an acute accent
	EXPECT_EQ(read("\xC3\xA9t\xC3\xA9"), U"\u00E9t\u00E9");
}

TEST(TextUtf8, ThreeBytesForTheEuro)
{
	EXPECT_EQ(read("\xE2\x82\xAC"), U"\u20AC");
}

TEST(TextUtf8, FourBytesForAnEmoji)
{
	EXPECT_EQ(read("\xF0\x9F\x98\x80"), U"\U0001F600");
}

TEST(TextUtf8, OnlyTheFirstOneIsTaken)
{
	std::string_view text = "\xC3\xA9t";
	EXPECT_EQ(takeCharacter(text), U'\u00E9');
	EXPECT_EQ(text, "t");
}

// All the characters there can be.
TEST(TextUtf8, EveryCharacterIsRead)
{
	int wrong = 0;
	for (char32_t number = 0; number <= 0x10FFFF; ++number) {
		if (number == 0xD800)
			number = 0xE000;	// between them, they are not characters
		const std::string bytes = write(number);
		std::string_view text = bytes;
		if ((takeCharacter(text) != number || !text.empty()) && ++wrong == 1)
			ADD_FAILURE() << "the first wrong one is " << static_cast<unsigned long>(number);
	}
	EXPECT_EQ(wrong, 0);
}

TEST(TextUtf8, AByteThatStartsNothing)
{
	EXPECT_EQ(read("a\x80" "b"), (std::u32string{ U'a', kBad, U'b' }));	// the middle of a character
	EXPECT_EQ(read("a\xFF" "b"), (std::u32string{ U'a', kBad, U'b' }));
}

TEST(TextUtf8, ACharacterCutByTheEnd)
{
	EXPECT_EQ(read("\xC3"), (std::u32string{ kBad }));
	EXPECT_EQ(read("\xE2\x82"), (std::u32string{ kBad, kBad }));
	EXPECT_EQ(read("\xF0\x9F\x98"), (std::u32string{ kBad, kBad, kBad }));
}

// The view ends there, but there are bytes after it: they are not its own.
TEST(TextUtf8, NothingIsReadAfterTheEnd)
{
	const std::string_view euro = "\xE2\x82\xAC";
	EXPECT_EQ(read(euro.substr(0, 2)), (std::u32string{ kBad, kBad }));
}

// The next character is not lost with it.
TEST(TextUtf8, ACharacterCutByAnother)
{
	EXPECT_EQ(read("\xC3" "a"), (std::u32string{ kBad, U'a' }));
	EXPECT_EQ(read("\xE2\x82" "a"), (std::u32string{ kBad, kBad, U'a' }));
	EXPECT_EQ(read("\xE2\xC3\xA9"), (std::u32string{ kBad, U'\u00E9' }));
}

// A slash written with 2 bytes went through the checks of many programs.
TEST(TextUtf8, MoreBytesThanNeeded)
{
	EXPECT_EQ(read("\xC0\xAF"), (std::u32string{ kBad, kBad }));
	EXPECT_EQ(read("\xC1\xBF"), (std::u32string{ kBad, kBad }));
	EXPECT_EQ(read("\xE0\x9F\xBF"), (std::u32string{ kBad, kBad, kBad }));
	EXPECT_EQ(read("\xF0\x8F\xBF\xBF"), (std::u32string{ kBad, kBad, kBad, kBad }));
}

TEST(TextUtf8, NumbersThatAreNotCharacters)
{
	EXPECT_EQ(read("\xED\xA0\x80"), (std::u32string{ kBad, kBad, kBad }));			// 0xD800
	EXPECT_EQ(read("\xED\xBF\xBF"), (std::u32string{ kBad, kBad, kBad }));			// 0xDFFF
	EXPECT_EQ(read("\xF4\x90\x80\x80"), (std::u32string{ kBad, kBad, kBad, kBad }));	// 0x110000
}

// All the characters there can be, again: what is written is what the standard says.
TEST(TextUtf8, EveryCharacterIsWritten)
{
	int wrong = 0;
	for (char32_t number = 0; number <= 0x10FFFF; ++number) {
		if (number == 0xD800)
			number = 0xE000;	// between them, they are not characters
		std::string text = "a";
		appendCharacter(text, number);
		if (text != "a" + write(number) && ++wrong == 1)
			ADD_FAILURE() << "the first wrong one is " << static_cast<unsigned long>(number);
	}
	EXPECT_EQ(wrong, 0);
}

TEST(TextUtf8, WhatIsNotACharacterIsReplaced)
{
	for (const char32_t number : { char32_t{ 0xD800 }, char32_t{ 0xDFFF }, char32_t{ 0x110000 } }) {
		std::string text;
		appendCharacter(text, number);
		EXPECT_EQ(text, write(kBad));
	}
}
