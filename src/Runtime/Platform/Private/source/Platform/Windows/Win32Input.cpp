#include "Platform/Windows/Win32Input.h"

namespace lattice::platform::win32 {

	namespace {
		// Windows' reference values.
		constexpr float DEFAULT_DPI = 96.0f;	// USER_DEFAULT_SCREEN_DPI in <windows.h>
		constexpr float WHEEL_NOTCH = 120.0f;	// WHEEL_DELTA in <windows.h>: one notch

		// UTF-16 surrogates.
		constexpr char16_t HIGH_FIRST = 0xD800;
		constexpr char16_t HIGH_LAST = 0xDBFF;
		constexpr char16_t LOW_FIRST = 0xDC00;
		constexpr char16_t LOW_LAST = 0xDFFF;
	}

	Key keyFromScanCode(std::uint16_t scanCode, bool extended) noexcept
	{
		// Extended keys: the E0 prefix. Most share their code with a numpad key.
		if (extended) {
			switch (scanCode) {
			// Editing
			case 0x52: return Key::Insert;
			case 0x53: return Key::Delete;
			case 0x47: return Key::Home;
			case 0x4F: return Key::End;
			case 0x49: return Key::PageUp;
			case 0x51: return Key::PageDown;

			// Arrows
			case 0x4B: return Key::Left;
			case 0x4D: return Key::Right;
			case 0x48: return Key::Up;
			case 0x50: return Key::Down;

			// Numpad keys that only exist extended
			case 0x35: return Key::NumpadDivide;
			case 0x1C: return Key::NumpadEnter;

			// Modifiers on the right, and the Windows keys
			case 0x1D: return Key::RightControl;
			case 0x38: return Key::RightAlt;
			case 0x5B: return Key::LeftSuper;
			case 0x5C: return Key::RightSuper;
			case 0x5D: return Key::Menu;

			// System: Windows' quirks (NumLock is extended, PrintScreen is E0 37)
			case 0x45: return Key::NumLock;
			case 0x37: return Key::PrintScreen;

			default: return Key::Unknown;
			}
		}

		switch (scanCode) {
		// Letters, by rows
		case 0x10: return Key::Q;
		case 0x11: return Key::W;
		case 0x12: return Key::E;
		case 0x13: return Key::R;
		case 0x14: return Key::T;
		case 0x15: return Key::Y;
		case 0x16: return Key::U;
		case 0x17: return Key::I;
		case 0x18: return Key::O;
		case 0x19: return Key::P;
		case 0x1E: return Key::A;
		case 0x1F: return Key::S;
		case 0x20: return Key::D;
		case 0x21: return Key::F;
		case 0x22: return Key::G;
		case 0x23: return Key::H;
		case 0x24: return Key::J;
		case 0x25: return Key::K;
		case 0x26: return Key::L;
		case 0x2C: return Key::Z;
		case 0x2D: return Key::X;
		case 0x2E: return Key::C;
		case 0x2F: return Key::V;
		case 0x30: return Key::B;
		case 0x31: return Key::N;
		case 0x32: return Key::M;

		// Top row digits
		case 0x02: return Key::Num1;
		case 0x03: return Key::Num2;
		case 0x04: return Key::Num3;
		case 0x05: return Key::Num4;
		case 0x06: return Key::Num5;
		case 0x07: return Key::Num6;
		case 0x08: return Key::Num7;
		case 0x09: return Key::Num8;
		case 0x0A: return Key::Num9;
		case 0x0B: return Key::Num0;

		// Function keys (F11 and F12 came later, far from the others)
		case 0x3B: return Key::F1;
		case 0x3C: return Key::F2;
		case 0x3D: return Key::F3;
		case 0x3E: return Key::F4;
		case 0x3F: return Key::F5;
		case 0x40: return Key::F6;
		case 0x41: return Key::F7;
		case 0x42: return Key::F8;
		case 0x43: return Key::F9;
		case 0x44: return Key::F10;
		case 0x57: return Key::F11;
		case 0x58: return Key::F12;

		// Control keys
		case 0x01: return Key::Escape;
		case 0x1C: return Key::Enter;
		case 0x0F: return Key::Tab;
		case 0x0E: return Key::Backspace;
		case 0x39: return Key::Space;

		// Punctuation
		case 0x0C: return Key::Minus;
		case 0x0D: return Key::Equal;
		case 0x1A: return Key::LeftBracket;
		case 0x1B: return Key::RightBracket;
		case 0x2B: return Key::Backslash;
		case 0x27: return Key::Semicolon;
		case 0x28: return Key::Apostrophe;
		case 0x29: return Key::Grave;
		case 0x33: return Key::Comma;
		case 0x34: return Key::Period;
		case 0x35: return Key::Slash;
		case 0x56: return Key::NonUsBackslash;

		// Locks and system
		case 0x3A: return Key::CapsLock;
		case 0x46: return Key::ScrollLock;
		case 0x45: return Key::Pause;

		// Numeric keypad
		case 0x52: return Key::Numpad0;
		case 0x4F: return Key::Numpad1;
		case 0x50: return Key::Numpad2;
		case 0x51: return Key::Numpad3;
		case 0x4B: return Key::Numpad4;
		case 0x4C: return Key::Numpad5;
		case 0x4D: return Key::Numpad6;
		case 0x47: return Key::Numpad7;
		case 0x48: return Key::Numpad8;
		case 0x49: return Key::Numpad9;
		case 0x53: return Key::NumpadDecimal;
		case 0x37: return Key::NumpadMultiply;
		case 0x4A: return Key::NumpadSubtract;
		case 0x4E: return Key::NumpadAdd;

		// Modifiers on the left
		case 0x2A: return Key::LeftShift;
		case 0x36: return Key::RightShift;	// not extended: the right Shift is a key of its own
		case 0x1D: return Key::LeftControl;
		case 0x38: return Key::LeftAlt;

		default: return Key::Unknown;
		}
	}

	std::optional<char32_t> Utf16Decoder::feed(char16_t unit) noexcept
	{
		// 1. First half of a pair: wait for the second. A second high one replaces the first.
		if (unit >= HIGH_FIRST && unit <= HIGH_LAST) {
			_highSurrogate = unit;
			return std::nullopt;
		}

		// 2. Second half: combine, if the first one is there.
		if (unit >= LOW_FIRST && unit <= LOW_LAST) {
			if (_highSurrogate == 0)
				return std::nullopt;	// a lone second half: dropped
			const char32_t high = static_cast<char32_t>(_highSurrogate - HIGH_FIRST);	// 10 bits
			const char32_t low = static_cast<char32_t>(unit - LOW_FIRST);				// 10 bits
			_highSurrogate = 0;
			return 0x10000 + ((high << 10) | low);
		}

		// 3. Anything else: a first half still waiting is lost.
		_highSurrogate = 0;

		// C0 controls, Delete and C1 controls are not text.
		if (unit < 0x20 || (unit >= 0x7F && unit <= 0x9F))
			return std::nullopt;

		return static_cast<char32_t>(unit);
	}

	void Utf16Decoder::reset() noexcept
	{
		_highSurrogate = 0;
	}

	float dpiScale(std::uint32_t dpi) noexcept
	{
		// Convert first: 120 / 96 in integers is 1.
		return static_cast<float>(dpi) / DEFAULT_DPI;
	}

	float wheelNotches(int delta) noexcept
	{
		return static_cast<float>(delta) / WHEEL_NOTCH;
	}

}
