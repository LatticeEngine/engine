#pragma once

/// @file
/// Event: what the platform layer reports, one struct per kind of event (ADR-0013, section 4).

#include <cstdint>
#include <variant>
#include "Platform/Key.h"
#include "Platform/MouseButton.h"

namespace lattice::platform {
	// ---- Window ----------------------------------------------------------------------------
	/// The user asked to close the window (close button, Alt+F4). The window is still open.
	struct WindowClosed{};

	/// The client area changed size.
	struct WindowResized
	{
		std::uint32_t width = 0u;	///< physical pixels
		std::uint32_t height = 0u;	///< physical pixels
	};

	/// The window gained or lost the keyboard focus.
	struct WindowFocusChanged 
	{ 
		bool focused = false;	///< true when gained
	};
	/// The window was minimised: nothing to render until WindowRestored.
	struct WindowMinimized {};
	/// The window came back from minimised.
	struct WindowRestored {};

	/// The window moved to a screen with another DPI, or the user changed the scale.
	struct DpiChanged 
	{ 
		float scale = 1.0f;	///< 1.0 at 96 dpi (100 %)
	};

	// ---- Keyboard --------------------------------------------------------------------------

	/// A key went down, or repeats while held.
	struct KeyPressed 
	{ 
		Key key = Key::Unknown;	///< which key
		bool repeat = false;	///< true for the auto-repeats of a held key
	}; 

	/// A key went up.
	struct KeyReleased 
	{ 
		Key key = Key::Unknown;	///< which key
	};

	/// A character typed, after the keyboard layout: for text fields, not for controls.
	struct TextInput 
	{ 
		char32_t codepoint = 0;	///< Unicode code point, control characters excluded
	};

	// ---- Mouse -----------------------------------------------------------------------------

	/// The mouse moved over the client area.
	struct MouseMoved
	{
		float x = 0.0f;	///< pixels from the left edge
		float y = 0.0f;	///< pixels from the top edge, y down
	};

	/// A mouse button went down.
	struct MouseButtonPressed
	{
		MouseButton button = MouseButton::Left;	///< which button
	};

	/// A mouse button went up.
	struct MouseButtonReleased
	{
		MouseButton button = MouseButton::Left;	///< which button
	};

	/// The wheel turned.
	struct MouseWheel
	{
		float delta = 0.0f;	///< notches, positive away from the user
	};

	// ---- The event -------------------------------------------------------------------------
	/// One event of any kind: use std::visit, or std::get_if for a single kind.
	using Event = std::variant<DpiChanged, WindowClosed, WindowResized, WindowFocusChanged, WindowMinimized, WindowRestored, KeyPressed, KeyReleased, TextInput, MouseMoved, MouseButtonPressed, MouseButtonReleased, MouseWheel>;
}