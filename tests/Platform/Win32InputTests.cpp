#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <vector>

#include "Platform/Windows/Win32Input.h"

// ADR-0013, amendment for step 3: the pure part of the Win32 layer, tested without a window.
//
//   Key keyFromScanCode(std::uint16_t scanCode, bool extended)   set 1 scan codes to Key
//   Utf16Decoder::feed(char16_t) -> std::optional<char32_t>      WM_CHAR units to code points
//   float dpiScale(std::uint32_t dpi)                             dpi / 96
//   float wheelNotches(int delta)                                 delta / 120

namespace {
	using lattice::platform::Key;
	using lattice::platform::keyCount;
	using namespace lattice::platform::win32;

	struct ScanCode {
		std::uint16_t code;
		bool extended;
		Key key;
	};

	// The whole table, set 1 (what Windows gives in WM_KEYDOWN), as the reference.
	const std::vector<ScanCode> TABLE = {
		// Letters, by rows
		{0x10, false, Key::Q}, {0x11, false, Key::W}, {0x12, false, Key::E}, {0x13, false, Key::R},
		{0x14, false, Key::T}, {0x15, false, Key::Y}, {0x16, false, Key::U}, {0x17, false, Key::I},
		{0x18, false, Key::O}, {0x19, false, Key::P},
		{0x1E, false, Key::A}, {0x1F, false, Key::S}, {0x20, false, Key::D}, {0x21, false, Key::F},
		{0x22, false, Key::G}, {0x23, false, Key::H}, {0x24, false, Key::J}, {0x25, false, Key::K},
		{0x26, false, Key::L},
		{0x2C, false, Key::Z}, {0x2D, false, Key::X}, {0x2E, false, Key::C}, {0x2F, false, Key::V},
		{0x30, false, Key::B}, {0x31, false, Key::N}, {0x32, false, Key::M},

		// Top row digits
		{0x02, false, Key::Num1}, {0x03, false, Key::Num2}, {0x04, false, Key::Num3},
		{0x05, false, Key::Num4}, {0x06, false, Key::Num5}, {0x07, false, Key::Num6},
		{0x08, false, Key::Num7}, {0x09, false, Key::Num8}, {0x0A, false, Key::Num9},
		{0x0B, false, Key::Num0},

		// Function keys
		{0x3B, false, Key::F1}, {0x3C, false, Key::F2}, {0x3D, false, Key::F3}, {0x3E, false, Key::F4},
		{0x3F, false, Key::F5}, {0x40, false, Key::F6}, {0x41, false, Key::F7}, {0x42, false, Key::F8},
		{0x43, false, Key::F9}, {0x44, false, Key::F10}, {0x57, false, Key::F11}, {0x58, false, Key::F12},

		// Control keys
		{0x01, false, Key::Escape}, {0x1C, false, Key::Enter}, {0x0F, false, Key::Tab},
		{0x0E, false, Key::Backspace}, {0x39, false, Key::Space},

		// Punctuation
		{0x0C, false, Key::Minus}, {0x0D, false, Key::Equal}, {0x1A, false, Key::LeftBracket},
		{0x1B, false, Key::RightBracket}, {0x2B, false, Key::Backslash}, {0x27, false, Key::Semicolon},
		{0x28, false, Key::Apostrophe}, {0x29, false, Key::Grave}, {0x33, false, Key::Comma},
		{0x34, false, Key::Period}, {0x35, false, Key::Slash}, {0x56, false, Key::NonUsBackslash},

		// Locks and system
		{0x3A, false, Key::CapsLock}, {0x46, false, Key::ScrollLock}, {0x45, true, Key::NumLock},
		{0x37, true, Key::PrintScreen}, {0x45, false, Key::Pause},

		// Editing (extended)
		{0x52, true, Key::Insert}, {0x53, true, Key::Delete}, {0x47, true, Key::Home},
		{0x4F, true, Key::End}, {0x49, true, Key::PageUp}, {0x51, true, Key::PageDown},

		// Arrows (extended)
		{0x4B, true, Key::Left}, {0x4D, true, Key::Right}, {0x48, true, Key::Up}, {0x50, true, Key::Down},

		// Numeric keypad: the same codes as editing and arrows, without the extended flag
		{0x52, false, Key::Numpad0}, {0x4F, false, Key::Numpad1}, {0x50, false, Key::Numpad2},
		{0x51, false, Key::Numpad3}, {0x4B, false, Key::Numpad4}, {0x4C, false, Key::Numpad5},
		{0x4D, false, Key::Numpad6}, {0x47, false, Key::Numpad7}, {0x48, false, Key::Numpad8},
		{0x49, false, Key::Numpad9}, {0x53, false, Key::NumpadDecimal}, {0x35, true, Key::NumpadDivide},
		{0x37, false, Key::NumpadMultiply}, {0x4A, false, Key::NumpadSubtract},
		{0x4E, false, Key::NumpadAdd}, {0x1C, true, Key::NumpadEnter},

		// Modifiers
		{0x2A, false, Key::LeftShift}, {0x36, false, Key::RightShift},
		{0x1D, false, Key::LeftControl}, {0x1D, true, Key::RightControl},
		{0x38, false, Key::LeftAlt}, {0x38, true, Key::RightAlt},
		{0x5B, true, Key::LeftSuper}, {0x5C, true, Key::RightSuper}, {0x5D, true, Key::Menu},
	};
}

// =============================================================================================
// keyFromScanCode
// =============================================================================================

TEST(Win32ScanCode, TheKeysOfWasdArePositions)
{
	// On AZERTY these keys print Z, Q, S, D: the game sees W, A, S, D.
	EXPECT_EQ(keyFromScanCode(0x11, false), Key::W);
	EXPECT_EQ(keyFromScanCode(0x1E, false), Key::A);
	EXPECT_EQ(keyFromScanCode(0x1F, false), Key::S);
	EXPECT_EQ(keyFromScanCode(0x20, false), Key::D);
}

TEST(Win32ScanCode, EveryCodeOfTheTable)
{
	for (const ScanCode& entry : TABLE)
		EXPECT_EQ(keyFromScanCode(entry.code, entry.extended), entry.key)
			<< "scan code 0x" << std::hex << entry.code << (entry.extended ? " extended" : "");
}

TEST(Win32ScanCode, TheExtendedFlagChangesTheKey)
{
	EXPECT_EQ(keyFromScanCode(0x48, false), Key::Numpad8);
	EXPECT_EQ(keyFromScanCode(0x48, true), Key::Up);
	EXPECT_EQ(keyFromScanCode(0x1D, false), Key::LeftControl);
	EXPECT_EQ(keyFromScanCode(0x1D, true), Key::RightControl);
	EXPECT_EQ(keyFromScanCode(0x1C, false), Key::Enter);
	EXPECT_EQ(keyFromScanCode(0x1C, true), Key::NumpadEnter);
	EXPECT_EQ(keyFromScanCode(0x38, true), Key::RightAlt);	// AltGr on AZERTY
}

TEST(Win32ScanCode, EveryKeyHasAScanCode)
{
	// The table covers the whole enum: no Key is unreachable from the keyboard.
	std::set<Key> reached;
	for (const ScanCode& entry : TABLE)
		reached.insert(entry.key);
	for (std::size_t i = 1; i < keyCount; ++i)
		EXPECT_TRUE(reached.count(static_cast<Key>(i))) << "Key #" << i << " has no scan code";
}

TEST(Win32ScanCode, NoTwoScanCodesGiveTheSameKey)
{
	std::set<Key> seen;
	for (std::uint16_t code = 0; code < 0x100; ++code) {
		for (const bool extended : {false, true}) {
			const Key key = keyFromScanCode(code, extended);
			if (key == Key::Unknown)
				continue;
			EXPECT_TRUE(seen.insert(key).second)
				<< "scan code 0x" << std::hex << code << (extended ? " extended" : "") << " repeats a key";
		}
	}
	EXPECT_EQ(seen.size(), keyCount - 1);	// every key but Unknown
}

TEST(Win32ScanCode, UnknownCodesGiveUnknown)
{
	EXPECT_EQ(keyFromScanCode(0x00, false), Key::Unknown);
	EXPECT_EQ(keyFromScanCode(0x7F, false), Key::Unknown);
	EXPECT_EQ(keyFromScanCode(0x11, true), Key::Unknown);	// W has no extended version
	EXPECT_EQ(keyFromScanCode(0xFF, false), Key::Unknown);
	EXPECT_EQ(keyFromScanCode(0x1234, false), Key::Unknown);	// out of the 8-bit range
}

// =============================================================================================
// Utf16Decoder
// =============================================================================================

TEST(Win32Utf16, AsciiPassesThrough)
{
	Utf16Decoder decoder;
	EXPECT_EQ(decoder.feed(u'a'), std::optional<char32_t>(U'a'));
	EXPECT_EQ(decoder.feed(u'Z'), std::optional<char32_t>(U'Z'));
	EXPECT_EQ(decoder.feed(u' '), std::optional<char32_t>(U' '));	// space is text
}

TEST(Win32Utf16, BmpCharactersAreOneUnit)
{
	Utf16Decoder decoder;
	EXPECT_EQ(decoder.feed(char16_t{0x00EA}), std::optional<char32_t>(0x00EA));	// e circumflex
	EXPECT_EQ(decoder.feed(char16_t{0x20AC}), std::optional<char32_t>(0x20AC));	// euro sign
}

TEST(Win32Utf16, ASurrogatePairIsOneCodePoint)
{
	// U+1F3AE (video game controller) is D83C DFAE in UTF-16.
	Utf16Decoder decoder;
	EXPECT_EQ(decoder.feed(char16_t{0xD83C}), std::nullopt);	// waits for the second half
	EXPECT_EQ(decoder.feed(char16_t{0xDFAE}), std::optional<char32_t>(0x1F3AE));
	EXPECT_EQ(decoder.feed(u'a'), std::optional<char32_t>(U'a'));	// and goes on normally
}

TEST(Win32Utf16, TheLimitsOfThePairs)
{
	Utf16Decoder decoder;
	EXPECT_EQ(decoder.feed(char16_t{0xD800}), std::nullopt);
	EXPECT_EQ(decoder.feed(char16_t{0xDC00}), std::optional<char32_t>(0x10000));	// the first
	EXPECT_EQ(decoder.feed(char16_t{0xDBFF}), std::nullopt);
	EXPECT_EQ(decoder.feed(char16_t{0xDFFF}), std::optional<char32_t>(0x10FFFF));	// the last
}

TEST(Win32Utf16, ALoneLowSurrogateIsDropped)
{
	Utf16Decoder decoder;
	EXPECT_EQ(decoder.feed(char16_t{0xDFAE}), std::nullopt);
	EXPECT_EQ(decoder.feed(u'a'), std::optional<char32_t>(U'a'));
}

TEST(Win32Utf16, AHighSurrogateWithoutItsPairIsDropped)
{
	Utf16Decoder decoder;
	EXPECT_EQ(decoder.feed(char16_t{0xD83C}), std::nullopt);
	EXPECT_EQ(decoder.feed(u'a'), std::optional<char32_t>(U'a'));	// the 'a' is kept
	EXPECT_EQ(decoder.feed(char16_t{0xDFAE}), std::nullopt);		// the high one was forgotten
}

TEST(Win32Utf16, TwoHighSurrogatesKeepTheSecond)
{
	Utf16Decoder decoder;
	EXPECT_EQ(decoder.feed(char16_t{0xD800}), std::nullopt);
	EXPECT_EQ(decoder.feed(char16_t{0xD83C}), std::nullopt);
	EXPECT_EQ(decoder.feed(char16_t{0xDFAE}), std::optional<char32_t>(0x1F3AE));
}

TEST(Win32Utf16, ControlCharactersAreNotText)
{
	// Enter, Backspace, Tab, Escape are keys (KeyPressed), not text.
	Utf16Decoder decoder;
	EXPECT_EQ(decoder.feed(u'\r'), std::nullopt);
	EXPECT_EQ(decoder.feed(u'\n'), std::nullopt);
	EXPECT_EQ(decoder.feed(u'\b'), std::nullopt);
	EXPECT_EQ(decoder.feed(u'\t'), std::nullopt);
	EXPECT_EQ(decoder.feed(char16_t{0x1B}), std::nullopt);	// Escape
	EXPECT_EQ(decoder.feed(char16_t{0x00}), std::nullopt);
	EXPECT_EQ(decoder.feed(char16_t{0x7F}), std::nullopt);	// Delete
	EXPECT_EQ(decoder.feed(char16_t{0x80}), std::nullopt);	// C1 controls
	EXPECT_EQ(decoder.feed(char16_t{0x9F}), std::nullopt);
	EXPECT_EQ(decoder.feed(char16_t{0xA0}), std::optional<char32_t>(0xA0));	// no-break space is text
}

TEST(Win32Utf16, ResetForgetsAPendingHalf)
{
	Utf16Decoder decoder;
	EXPECT_EQ(decoder.feed(char16_t{0xD83C}), std::nullopt);
	decoder.reset();
	EXPECT_EQ(decoder.feed(char16_t{0xDFAE}), std::nullopt);
}

// =============================================================================================
// dpiScale and wheelNotches
// =============================================================================================

TEST(Win32Conversion, DpiScaleIsRelativeTo96)
{
	EXPECT_FLOAT_EQ(dpiScale(96), 1.0f);
	EXPECT_FLOAT_EQ(dpiScale(120), 1.25f);
	EXPECT_FLOAT_EQ(dpiScale(144), 1.5f);
	EXPECT_FLOAT_EQ(dpiScale(192), 2.0f);
}

TEST(Win32Conversion, WheelNotchesAreRelativeTo120)
{
	EXPECT_FLOAT_EQ(wheelNotches(120), 1.0f);
	EXPECT_FLOAT_EQ(wheelNotches(-120), -1.0f);
	EXPECT_FLOAT_EQ(wheelNotches(240), 2.0f);
	EXPECT_FLOAT_EQ(wheelNotches(30), 0.25f);	// a touchpad or a free wheel
	EXPECT_FLOAT_EQ(wheelNotches(0), 0.0f);
}
