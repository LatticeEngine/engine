#pragma once

/// @file
/// Cursor: the shapes of the mouse (ADR-0029, section 7).

#include <cstdint>

namespace lattice::platform {
	/// What the mouse looks like over a window. It tells what a click would do.
	enum class Cursor : std::uint8_t {
		Arrow,
		Text,				///< a text can be typed there
		ResizeHorizontal,	///< a side that moves to the left and to the right
		ResizeVertical		///< a side that moves up and down
	};
}
