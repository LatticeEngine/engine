#pragma once

/// @file
/// Input: keyboard and mouse state for the game (ADR-0013, section 5).

#include <array>
#include <cstddef>

#include "Math/Vector.h"
#include "Platform/Event.h"

namespace lattice::platform {

	/// Keyboard and mouse state, built from the events of the frame (ADR-0013, section 5 and its
	/// amendment). Pure: it knows nothing of Win32 and is tested by feeding it events.
	///
	/// Each frame: beginFrame(), then apply() for every event. Between two beginFrame(), the state
	/// does not change: every fixed step and the update of a frame see the same Input.
	class Input
	{
	public:
		/// Starts a frame: clears the "this frame" flags, the mouse delta and the wheel.
		/// Held keys, held buttons and the mouse position stay.
		void beginFrame() noexcept;

		/// Applies one event of the frame. Window, DPI and text events are ignored.
		/// Losing the focus releases every held key and button.
		void apply(const Event& event) noexcept;

		/// Held now.
		[[nodiscard]] bool isKeyDown(Key key) const noexcept;
		/// Went down during this frame (repeats excluded).
		[[nodiscard]] bool wasKeyPressed(Key key) const noexcept;
		/// Went up during this frame.
		[[nodiscard]] bool wasKeyReleased(Key key) const noexcept;

		/// Held now.
		[[nodiscard]] bool isMouseButtonDown(MouseButton button) const noexcept;
		/// Went down during this frame.
		[[nodiscard]] bool wasMouseButtonPressed(MouseButton button) const noexcept;
		/// Went up during this frame.
		[[nodiscard]] bool wasMouseButtonReleased(MouseButton button) const noexcept;

		/// Client area, pixels, origin at the top left, y down.
		[[nodiscard]] math::Vec2 mousePosition() const noexcept;
		/// Sum of the moves of this frame. The first move after the construction or a focus loss
		/// only sets the position: the previous one is unknown.
		[[nodiscard]] math::Vec2 mouseDelta() const noexcept;
		/// Wheel notches this frame, positive away from the user.
		[[nodiscard]] float wheelDelta() const noexcept;

	private:
		// One flag per key, indexed by static_cast<std::size_t>(key). Three arrays, not one state
		// per key: a key pressed and released in the same frame is up, pressed AND released.
		std::array<bool, keyCount> _keysDown{};
		std::array<bool, keyCount> _keysPressed{};		// this frame
		std::array<bool, keyCount> _keysReleased{};		// this frame

		std::array<bool, mouseButtonCount> _buttonsDown{};
		std::array<bool, mouseButtonCount> _buttonsPressed{};	// this frame
		std::array<bool, mouseButtonCount> _buttonsReleased{};	// this frame

		math::Vec2 _mousePosition{};
		math::Vec2 _mouseDelta{};	// this frame
		float _wheelDelta = 0.0f;	// this frame
		bool _mousePositionKnown = false;	// false until the first MouseMoved, and after a focus loss
	};

}
