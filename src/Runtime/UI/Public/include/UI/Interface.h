#pragma once

/// @file
/// Interface: a tree of widgets, the mouse and the keyboard (ADR-0029, section 7).

#include "Math/Vector.h"
#include "Platform/Cursor.h"
#include "Platform/Event.h"
#include "Platform/MouseButton.h"
#include "UI/Canvas.h"
#include "UI/Widget.h"

namespace lattice::ui {
	/// Owns the root of the widgets, places them in the window, and gives them the events of the mouse and of the keyboard.
	///
	/// ```cpp
	/// interface.root().addChild<Button>(font, "Sun", [&] { toggleSun(); });
	/// // each frame
	/// for (const platform::Event& event : events)
	///		if (!interface.handle(event))
	///			game.apply(event);			// the widgets did not want it
	/// interface.arrange(window);
	/// interface.draw(canvas);
	/// ```
	///
	/// A button of the mouse goes to the widget under it, then to its parents, until one takes it. That one then has the mouse until
	/// the button goes up: no other widget is hovered or pressed in between. The wheel goes the same way, for one event.
	///
	/// A click also gives the keyboard to the widget that takes it, if it wantsKeyboard(), and takes it away from any other.
	class Interface {
	public:
		Interface() noexcept { _root._interface = this; }

		/// A plain Widget, as large as the window: its children are on top of each other. Add yours to it.
		[[nodiscard]] Widget& root() noexcept { return _root; }

		/// Gives an event to the widgets.
		/// @return Whether one took it: the game must then ignore it. Always false for a move of the mouse, which everyone can follow.
		bool handle(const platform::Event& event);

		/// Measures and places all the widgets. The ones under the mouse can change without a move of it.
		/// @param size of the window, in pixels.
		void arrange(const math::Vec2& size);
		/// Draws all the widgets.
		/// @pre arrange() was called since the last change.
		void draw(const Canvas& canvas) { _root.draw(canvas); }

		/// The shape that the mouse must have: Window::setCursor.
		[[nodiscard]] platform::Cursor cursor() const noexcept;

	private:
		friend class Widget;	// forgetBelow

		// The widgets below this one are about to be destroyed: none of them has the mouse nor the keyboard any more, and none hears of it.
		void forgetBelow(const Widget& widget) noexcept;
		// Finds what is under the mouse, and changes the _hovered of the widgets. While one is pressed, only that one can be hovered.
		void updateHovered();
		// _hovered = hovered for widget and all its parents. widget can be null.
		static void setHovered(Widget* widget, bool hovered) noexcept;
		// Gives the button to the widget under the mouse, then to its parents. Whether one took it.
		bool press(platform::MouseButton button);
		// The widget that had taken a button lets go of it, and hears of it.
		void release();
		// Gives the wheel to the widget under the mouse, then to its parents. Whether one took it.
		bool turnWheel(float notches);
		// Gives the key to the widget that has the keyboard. Whether it took it.
		bool pressKey(platform::Key key);
		// Remembers whether the key is down, if it is one of the modifiers.
		void keepModifier(platform::Key key, bool isDown) noexcept;
		// Gives the keyboard to widget, or to nobody if it is null.
		void focus(Widget* widget);
		// A widget that is hidden, or below a hidden one, loses the keyboard: nobody would see where the text goes.
		void checkFocus();
		// The window lost the focus: nothing is hovered nor pressed any more, and no widget hears of it.
		void forgetMouse();

		static constexpr math::Vec2 kNowhere{ -1.0f, -1.0f };	// outside the window

		Widget _root;
		math::Vec2 _mouse{ kNowhere };
		Widget* _hovered{ nullptr };	// the deepest one under the mouse: its parents are hovered too
		Widget* _pressed{ nullptr };	// the one that took _button, still down
		platform::MouseButton _button{ platform::MouseButton::Left };
		Widget* _focused{ nullptr };	// the one that has the keyboard
		bool _control{ false };	// whether these keys are down
		bool _shift{ false };
		bool _alt{ false };
	};
}
