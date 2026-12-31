#pragma once

/// @file
/// Widget: a piece of an interface that stays in memory (ADR-0029, section 7).

#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

#include "Math/Vector.h"
#include "Platform/Cursor.h"
#include "Platform/Key.h"
#include "Platform/MouseButton.h"
#include "UI/Rect.h"

namespace lattice::ui {
	class Interface;
	struct Canvas;

	/// The keys that change the meaning of another one, while they are down.
	struct Modifiers {
		bool control{ false };	///< not with Alt: together they are AltGr, which types characters such as @
		bool shift{ false };
	};

	/// A piece of an interface: a text, a button, a row of others. Widgets make a tree, and each one owns its children.
	///
	/// Their places are found in two passes, each frame, then they draw:
	///
	/// ```cpp
	/// root.measure();				// from the children up: "I would like 120 x 30"
	/// root.arrange(window);		// from the top down: "here is your place"
	/// root.draw(canvas);			// a parent, then its children over it
	/// ```
	///
	/// A kind of widget changes onMeasure(), onArrange() and onDraw(). The ones of Widget itself put its children on top of each other,
	/// each in the whole place, and draw nothing.
	class Widget {
	public:
		Widget() = default;
		virtual ~Widget() = default;
		// Its children point to it: it stays where it is.
		Widget(const Widget&) = delete;
		Widget& operator=(const Widget&) = delete;

		/// Makes a widget and puts it after the other children: `column.addChild<Text>(font, "Sun")`.
		/// @return The new child, which lives as long as this widget.
		template <typename T, typename... Args>
		T& addChild(Args&&... args)
		{
			static_assert(std::is_base_of_v<Widget, T>, "a child must be a Widget");
			auto child = std::make_unique<T>(std::forward<Args>(args)...);
			T& added = *child;
			added._parent = this;
			_children.push_back(std::move(child));
			return added;
		}

		/// Destroys all its children, to make others: a list whose content changed.
		/// @pre Not called while one of them, or one below, handles an event: it would destroy the code that runs. Between two frames is
		/// always right.
		void removeChildren();

		/// In the order they were added.
		[[nodiscard]] const std::vector<std::unique_ptr<Widget>>& children() const noexcept { return _children; }
		/// Null for the root.
		[[nodiscard]] Widget* parent() const noexcept { return _parent; }

		/// First pass: finds the size that this widget and all those below would like.
		/// @return The new desiredSize().
		math::Vec2 measure();
		/// The answer of the last measure(), in pixels. (0, 0) before the first one.
		[[nodiscard]] const math::Vec2& desiredSize() const noexcept { return _desiredSize; }

		/// Second pass: gives this widget its place, and theirs to all those below. The place can be smaller or larger than what it
		/// would like.
		/// @pre measure() was called on the root since the last change.
		void arrange(const Rect& rect);
		/// The place given by the last arrange(), in pixels of the window. Empty before the first one.
		[[nodiscard]] const Rect& rect() const noexcept { return _rect; }

		/// The widget that the mouse would touch there: the deepest one, and among children that are on top of each other, the one in front.
		/// @param position in pixels of the window.
		/// @return Null if the point is outside this widget, or if it is hidden. A child that goes out of its parent is not touched there.
		[[nodiscard]] virtual Widget* widgetAt(const math::Vec2& position) noexcept;
		/// Hides this widget and all those below, or shows them again. A hidden one is not drawn and the mouse goes through it, but it keeps
		/// its room: the others do not move.
		void setVisible(bool visible) noexcept { _visible = visible; }
		/// Whether it is hidden itself: a visible one can still be below a hidden one.
		[[nodiscard]] bool isVisible() const noexcept { return _visible; }

		/// In a Column or a Row, takes the room that the others leave, instead of the size it would like. Several ones share it equally.
		void setFilling(bool filling) noexcept { _filling = filling; }
		[[nodiscard]] bool isFilling() const noexcept { return _filling; }
		/// Cuts what this widget and all those below draw at the sides of its place.
		void setClipped(bool clipped) noexcept { _clipped = clipped; }
		[[nodiscard]] bool isClipped() const noexcept { return _clipped; }

		/// Whether the mouse is over this widget, or over one below it. Kept by Interface.
		[[nodiscard]] bool isHovered() const noexcept { return _hovered; }
		/// Whether it has taken a button of the mouse, which is still down. Kept by Interface.
		[[nodiscard]] bool isPressed() const noexcept { return _pressed; }
		/// Whether it has the keyboard. One at most: the last one that took a button of the mouse, if it wantsKeyboard(). Kept by Interface.
		[[nodiscard]] bool isFocused() const noexcept { return _focused; }

		/// Draws this widget, then its children over it, in the order they were added.
		/// @pre arrange() was called on the root.
		void draw(const Canvas& canvas);

	protected:
		/// Says the size that this widget would like. Must call measure() on each child, even one whose size does not matter.
		///
		/// Here: enough for the widest child and for the highest one.
		virtual math::Vec2 onMeasure();
		/// Must call arrange() on each child. rect() is already the new place, and the desiredSize() of the children are known.
		///
		/// Here: the whole place for each.
		virtual void onArrange();
		/// Draws this widget alone, in rect(): draw() takes care of the children. It is only cut at the sides of its place if isClipped().
		///
		/// Here: nothing.
		virtual void onDraw(const Canvas& canvas);
		/// A button of the mouse went down over it, and none of the widgets below it took it.
		/// @return Whether it takes it. If so, its parents do not hear of it, and onMouseReleased() comes later, wherever the mouse is.
		///
		/// Here: no.
		virtual bool onMousePressed(platform::MouseButton button, const math::Vec2& position);
		/// The button that it had taken went up. Not called if the window lost the focus in between.
		/// @param position can be outside rect().
		///
		/// Here: nothing.
		virtual void onMouseReleased(platform::MouseButton button, const math::Vec2& position);
		/// The mouse moved, while the button that it had taken is down.
		/// @param position can be outside rect().
		///
		/// Here: nothing.
		virtual void onMouseDragged(const math::Vec2& position);
		/// The mouse moved over it, and none of the widgets below it is there. Not called while a button that a widget has taken is down.
		///
		/// Here: nothing.
		virtual void onMouseMoved(const math::Vec2& position);
		/// The wheel turned over it, and none of the widgets below it took it.
		/// @param notches positive away from the user: what is seen goes up.
		/// @return Whether it takes it. If so, its parents do not hear of it.
		///
		/// Here: no.
		virtual bool onMouseWheel(float notches);
		/// Whether a click on it gives it the keyboard. Here: no.
		[[nodiscard]] virtual bool wantsKeyboard() const noexcept { return false; }
		/// A key went down, or repeats, while it has the keyboard. Use onTextInput() for what is typed.
		/// @param key the place of the key, not what is printed on it: see platform::Key.
		/// @return Whether it takes it: the game then does not hear of it. If it takes Escape, it also loses the keyboard.
		///
		/// Here: no.
		virtual bool onKeyPressed(platform::Key key, const Modifiers& modifiers);
		/// A character was typed while it has the keyboard.
		/// @return Whether it takes it. Here: no.
		virtual bool onTextInput(char32_t character);
		/// It no longer has the keyboard: the user clicked somewhere else, or it took Escape. Not called when it is destroyed.
		///
		/// Here: nothing.
		virtual void onFocusLost();
		/// The shape of the mouse over it, and as long as it is pressed. Here: the arrow.
		[[nodiscard]] virtual platform::Cursor cursor() const noexcept { return platform::Cursor::Arrow; }

	private:
		friend class Interface;	// gives the events, and keeps the last three flags

		Widget* _parent{ nullptr };
		Interface* _interface{ nullptr };	// only of its root: it must forget the widgets that are destroyed
		std::vector<std::unique_ptr<Widget>> _children;
		math::Vec2 _desiredSize{};
		Rect _rect;
		bool _visible{ true };
		bool _filling{ false };
		bool _clipped{ false };
		bool _hovered{ false };
		bool _pressed{ false };
		bool _focused{ false };
	};
}
