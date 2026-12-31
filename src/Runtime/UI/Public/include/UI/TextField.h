#pragma once

/// @file
/// TextField: a line of text that the user types (ADR-0029, section 7).

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <utility>

#include "Math/Color.h"
#include "Math/Vector.h"
#include "UI/Text.h"
#include "UI/Widget.h"

namespace lattice::ui {
	class Font;

	/// How a TextField looks. The colours are as for DrawList::addRect.
	struct TextFieldStyle {
		math::Vec4 color{ math::srgbToLinear(math::Vec4(0.07f, 0.08f, 0.10f, 1.0f)) };
		math::Vec4 focused{ math::srgbToLinear(math::Vec4(0.30f, 0.55f, 0.95f, 1.0f)) };	///< a line under it, when it has the keyboard
		math::Vec4 hint{ math::srgbToLinear(math::Vec4(1.0f, 1.0f, 1.0f, 0.35f)) };
		TextStyle text;
		float padding{ 6.0f };	///< around its text, in pixels
		float width{ 160.0f };	///< that it would like, in pixels
	};

	/// A line of text that is typed after a click on it.
	///
	/// The arrows, Home and End move the place where the next character goes; Backspace and Delete remove the one before and after it;
	/// Ctrl+V pastes. Escape gives the keyboard back. Nothing can be selected yet.
	///
	/// With setOnDone(), the text only counts once the user is done with it: Enter or a click elsewhere keeps it, Escape puts back the one
	/// before.
	class TextField : public Widget {
	public:
		/// @param font must outlive it.
		/// @param hint what to type there, shown as long as it is empty. UTF-8, on one line.
		/// @param onChange called with the new text at each change by the user, while the events are read. Can be empty.
		TextField(const Font& font, std::string hint, std::function<void(const std::string&)> onChange, const TextFieldStyle& style = {});

		/// UTF-8, on one line.
		[[nodiscard]] const std::string& text() const noexcept { return _text; }
		/// Replaces the text, without calling onChange.
		void setText(std::string text);
		/// Calls onDone with the new text when the user is done, if it is another one: see TextField.
		void setOnDone(std::function<void(const std::string&)> onDone) { _onDone = std::move(onDone); }

	protected:
		math::Vec2 onMeasure() override;
		void onDraw(const Canvas& canvas) override;
		bool onMousePressed(platform::MouseButton button, const math::Vec2& position) override;
		[[nodiscard]] bool wantsKeyboard() const noexcept override { return true; }
		bool onKeyPressed(platform::Key key, const Modifiers& modifiers) override;
		bool onTextInput(char32_t character) override;
		[[nodiscard]] platform::Cursor cursor() const noexcept override { return platform::Cursor::Text; }
		void onFocusLost() override;

		// Removes the characters from one place to another, in bytes.
		void remove(std::size_t from, std::size_t to);

	private:
		// The user is done: calls _onDone if the text changed since the last time.
		void finish();
		// The start of the character before a place in _text, and of the one after it. The same place at the ends.
		[[nodiscard]] std::size_t before(std::size_t place) const noexcept;
		[[nodiscard]] std::size_t after(std::size_t place) const noexcept;
		// From the start of the text to a place in it, in pixels.
		[[nodiscard]] float widthTo(std::size_t place) const noexcept;
		void insert(std::string_view text);
		void changed();

		const Font* _font;
		std::string _text;
		std::string _hint;
		std::function<void(const std::string&)> _onChange;
		std::function<void(const std::string&)> _onDone;
		std::string _kept;	// the text the last time that the user was done, or that setText() was called
		TextFieldStyle _style;
		std::size_t _caret{ 0 };	// where the next character goes, in bytes: always between two characters
		float _scroll{ 0.0f };		// how much of the text is hidden on the left, in pixels
	};
}
