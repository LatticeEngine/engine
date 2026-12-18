#pragma once

/// @file
/// MouseButton: the buttons of the mouse (ADR-0013, section 5).

#include <cstddef>
#include <cstdint>

namespace lattice::platform {

	/// A mouse button (ADR-0013, section 5).
	enum class MouseButton : std::uint8_t
	{
		Left = 0,
		Right,
		Middle,	///< pressing the wheel
		X1,		///< side button, usually "back"
		X2,		///< side button, usually "forward"

		Count	///< not a button: the number of values, the size of a state array
	};

	/// The size of an array indexed by MouseButton.
	inline constexpr std::size_t mouseButtonCount = static_cast<std::size_t>(MouseButton::Count);

}
