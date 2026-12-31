#pragma once

/// @file
/// The two ways to write a text: ours, UTF-8, and the one of Windows, UTF-16.

#include <string>
#include <string_view>

namespace lattice::platform::win32 {
	/// For what the ...W functions of Windows take.
	[[nodiscard]] std::wstring toWide(std::string_view utf8);
	/// For what they give.
	[[nodiscard]] std::string toUtf8(std::wstring_view wide);
}
