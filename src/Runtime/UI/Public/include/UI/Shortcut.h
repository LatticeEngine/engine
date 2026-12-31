#pragma once

/// @file
/// The shortcuts of the keyboard, such as Ctrl+C.

#include <string_view>

#include "Platform/Key.h"
#include "UI/Widget.h"

namespace lattice::ui {
	/// Whether this is Ctrl and the key that prints letter.
	///
	/// A platform::Key is a place, which prints another letter on another keyboard: Ctrl+A is not at the same place on QWERTY and on AZERTY.
	/// @param letter in upper case.
	[[nodiscard]] bool isShortcut(platform::Key key, const Modifiers& modifiers, std::string_view letter);
}
