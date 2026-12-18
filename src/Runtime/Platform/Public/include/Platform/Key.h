#pragma once

/// @file
/// Key: physical keyboard keys (ADR-0013, section 5).

#include <cstddef>
#include <cstdint>

namespace lattice::platform {

	/// A physical key position, not a character (ADR-0013, section 5): scan codes, as USB HID.
	/// Each value is named after what the key prints on a US QWERTY layout, so Key::W is
	/// "the key at the place of W", which prints Z on AZERTY: WASD code works as ZQSD.
	/// Text (a name, a chat) does not go through Key: it comes from the TextInput event.
	enum class Key : std::uint16_t
	{
		Unknown = 0,	///< a scan code with no Key: never down

		// Letters
		A, B, C, D, E, F, G, H, I, J, K, L, M,
		N, O, P, Q, R, S, T, U, V, W, X, Y, Z,

		// Top row digits (above the letters, not the numeric keypad)
		Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,

		// Function keys
		F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,

		// Control keys
		Escape, Enter, Tab, Backspace, Space,

		// Punctuation, named after their US layout character
		Minus,			///< -  (")" on AZERTY)
		Equal,			///< =
		LeftBracket,	///< [  ("^" on AZERTY)
		RightBracket,	///< ]  ("$" on AZERTY)
		Backslash,		///< \  ("*" on AZERTY)
		Semicolon,		///< ;  ("M" on AZERTY)
		Apostrophe,		///< '  (u grave on AZERTY)
		Grave,			///< `  (superscript 2 on AZERTY)
		Comma,			///< ,  (";" on AZERTY)
		Period,			///< .  (":" on AZERTY)
		Slash,			///< /  ("!" on AZERTY)
		NonUsBackslash,	///< the extra key of ISO keyboards, left of Z ("<" on AZERTY)

		// Locks and system
		CapsLock, ScrollLock, NumLock, PrintScreen, Pause,

		// Editing
		Insert, Delete, Home, End, PageUp, PageDown,

		// Arrows
		Left, Right, Up, Down,

		// Numeric keypad
		Numpad0, Numpad1, Numpad2, Numpad3, Numpad4,
		Numpad5, Numpad6, Numpad7, Numpad8, Numpad9,
		NumpadDecimal, NumpadDivide, NumpadMultiply, NumpadSubtract, NumpadAdd, NumpadEnter,

		// Modifiers
		LeftShift, RightShift,
		LeftControl, RightControl,
		LeftAlt, RightAlt,		///< RightAlt is AltGr on AZERTY
		LeftSuper, RightSuper,	///< the Windows keys
		Menu,					///< the context menu key

		Count	///< not a key: the number of values, the size of a state array
	};

	/// The size of an array indexed by Key.
	inline constexpr std::size_t keyCount = static_cast<std::size_t>(Key::Count);

}
