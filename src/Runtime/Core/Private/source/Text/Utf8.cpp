#include "Text/Utf8.h"

#include <cstddef>

namespace lattice::text {
	namespace {
		// What the first byte of a character says.
		struct Start {
			std::size_t length;	// of the character, in bytes; 0: no character starts with this byte
			char32_t bits;		// the part of its number that is in this byte
			char32_t smallest;	// number that needs this length: a smaller one has a shorter way to be written
		};

		Start readStart(unsigned char byte) noexcept
		{
			if (byte < 0x80)			// 0xxxxxxx
				return { 1, byte, 0 };
			if ((byte & 0xE0) == 0xC0)	// 110xxxxx
				return { 2, byte & 0x1Fu, 0x80 };
			if ((byte & 0xF0) == 0xE0)	// 1110xxxx
				return { 3, byte & 0x0Fu, 0x800 };
			if ((byte & 0xF8) == 0xF0)	// 11110xxx
				return { 4, byte & 0x07u, 0x10000 };
			return { 0, 0, 0 };
		}

		// false for the numbers kept for UTF-16, and for those after the last one of Unicode.
		bool isCharacter(char32_t number) noexcept
		{
			return number <= 0x10FFFF && !(number >= 0xD800 && number <= 0xDFFF);
		}
	}

	char32_t takeCharacter(std::string_view& text) noexcept
	{
		const Start start = readStart(static_cast<unsigned char>(text[0]));
		char32_t number = start.bits;
		bool isValid = start.length != 0 && start.length <= text.size();
		for (std::size_t i = 1; isValid && i < start.length; ++i)
		{
			const auto byte = static_cast<unsigned char>(text[i]);
			isValid = (byte & 0xC0) == 0x80;		// 10xxxxxx
			number = (number << 6) | (byte & 0x3Fu);
		}

		if (!isValid || number < start.smallest || !isCharacter(number))
		{
			text.remove_prefix(1);
			return kReplacementCharacter;
		}
		text.remove_prefix(start.length);
		return number;
	}

	void appendCharacter(std::string& text, char32_t character)
	{
		if (!isCharacter(character))
			character = kReplacementCharacter;

		// The 6 bits that start at shift, in a byte that follows the first one: 10xxxxxx.
		const auto next = [character](int shift) { return static_cast<char>(0x80 | ((character >> shift) & 0x3F)); };
		if (character < 0x80)
			text += static_cast<char>(character);
		else if (character < 0x800)
		{
			text += static_cast<char>(0xC0 | (character >> 6));
			text += next(0);
		}
		else if (character < 0x10000)
		{
			text += static_cast<char>(0xE0 | (character >> 12));
			text += next(6);
			text += next(0);
		}
		else
		{
			text += static_cast<char>(0xF0 | (character >> 18));
			text += next(12);
			text += next(6);
			text += next(0);
		}
	}
}
