#pragma once

/// @file
/// The pure part of the Win32 layer (ADR-0013, amendment for step 3): no <windows.h>,
/// tested without a window.

#include <cstdint>
#include <optional>

#include "Platform/Key.h"

namespace lattice::platform::win32 {

	/// Scan code of WM_KEYDOWN (bits 16-23 of lParam) and its extended flag (bit 24) to a Key.
	/// Set 1 scan codes (the PC's); anything not in the table gives Key::Unknown.
	[[nodiscard]] Key keyFromScanCode(std::uint16_t scanCode, bool extended) noexcept;

	/// Turns the UTF-16 units of WM_CHAR into code points.
	///
	/// WM_CHAR gives UTF-16 units; a character outside the BMP (an emoji) arrives as two, a
	/// surrogate pair. feed() returns a code point when one is complete, and nothing for half a
	/// pair or a control character (Enter, Backspace, Tab, Escape are keys, not text).
	class Utf16Decoder
	{
	public:
		/// The code point completed by unit, or nothing (half a pair, control character).
		[[nodiscard]] std::optional<char32_t> feed(char16_t unit) noexcept;
		/// Forgets a half pair waiting (focus loss).
		void reset() noexcept;

	private:
		char16_t _highSurrogate = 0;	// 0: no half pair waiting
	};

	/// The scale of a dpi value: 96 dpi is 100 %, so 1.0.
	[[nodiscard]] float dpiScale(std::uint32_t dpi) noexcept;
	/// The delta of WM_MOUSEWHEEL in notches: 120 (WHEEL_DELTA) is one notch of a classic wheel.
	[[nodiscard]] float wheelNotches(int delta) noexcept;

}
