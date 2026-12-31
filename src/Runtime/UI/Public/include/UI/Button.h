#pragma once

/// @file
/// Button: a widget to click on (ADR-0029, section 7).

#include <functional>
#include <string>
#include <utility>

#include "Math/Vector.h"
#include "UI/Text.h"
#include "UI/Widget.h"

namespace lattice::ui {
	class Font;

	/// How a Button looks. The colours are as for DrawList::addRect.
	struct ButtonStyle {
		math::Vec4 color{ 0.05f, 0.06f, 0.08f, 1.0f };
		math::Vec4 hovered{ 0.09f, 0.11f, 0.15f, 1.0f };	///< the mouse is over it
		math::Vec4 pressed{ 0.03f, 0.15f, 0.45f, 1.0f };	///< and its left button is down
		math::Vec4 on{ 0.05f, 0.18f, 0.42f, 1.0f };			///< Button::setOn, when the mouse is not over it
		TextStyle text;
		float padding{ 6.0f };	///< around its text, in pixels
	};

	/// A text in a rectangle, that does something when it is clicked.
	///
	/// A click is the left button that goes down on it, then up on it too: moving away before letting go changes one's mind.
	class Button : public Widget {
	public:
		/// @param font must outlive it.
		/// @param text UTF-8, on one line.
		/// @param onClick called at each click, while the events are read. Can be empty.
		Button(const Font& font, std::string text, std::function<void()> onClick, const ButtonStyle& style = {});

		void setText(std::string text) { _text->setText(std::move(text)); }
		[[nodiscard]] const std::string& text() const noexcept { return _text->text(); }
		/// Replaces what a click does.
		void setOnClick(std::function<void()> onClick) { _onClick = std::move(onClick); }
		/// Lights it, for a button that turns something on and off. A click does not change it: onClick does.
		void setOn(bool on) noexcept { _on = on; }
		[[nodiscard]] bool isOn() const noexcept { return _on; }

	protected:
		void onDraw(const Canvas& canvas) override;
		bool onMousePressed(platform::MouseButton button, const math::Vec2& position) override;
		void onMouseReleased(platform::MouseButton button, const math::Vec2& position) override;

	private:
		std::function<void()> _onClick;
		ButtonStyle _style;
		Text* _text;	// a child
		bool _on{ false };
	};
}
