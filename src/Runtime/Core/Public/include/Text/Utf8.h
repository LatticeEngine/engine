#pragma once

/// @file
/// UTF-8: text whose characters take 1 to 4 bytes. All the text of the engine is written so.

#include <string>
#include <string_view>

namespace lattice::text {
	/// Shown in place of what is not a character: a question mark in a black diamond.
	inline constexpr char32_t kReplacementCharacter = 0xFFFD;

	/// Takes the first character of text: gives its number in Unicode, and moves the start of text after it.
	///
	/// ```cpp
	/// std::string_view rest = "\xC3\xA9t\xC3\xA9";	// ete with its accents: 5 bytes
	/// while (!rest.empty())
	///		draw(takeCharacter(rest));					// 0xE9, 't', 0xE9
	/// ```
	///
	/// Bytes that are not UTF-8 never stop the reading: it takes the first one alone and gives kReplacementCharacter. So are refused a
	/// character that is cut, one written with more bytes than it needs, and a number that Unicode does not have.
	/// @pre text is not empty.
	[[nodiscard]] char32_t takeCharacter(std::string_view& text) noexcept;

	/// Adds a character at the end of text: 1 to 4 bytes. One that Unicode does not have becomes kReplacementCharacter.
	void appendCharacter(std::string& text, char32_t character);
}
