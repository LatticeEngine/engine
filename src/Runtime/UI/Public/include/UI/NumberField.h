#pragma once

/// @file
/// NumberField: a number that is dragged or typed (ADR-0029, section 7).

#include <functional>
#include <string>

#include "UI/TextField.h"

namespace lattice::ui {
	/// What the numbers of a NumberField can be.
	struct NumberRange {
		double min{ -1.0e30 };
		double max{ 1.0e30 };
		double step{ 0.01 };		///< for each pixel that the mouse moves, when the number is small: a large one goes faster
		bool isWhole{ false };		///< no digits after the point
	};

	/// A number. Moving the mouse to the left or to the right with the button down changes it; a click opens it as a TextField, where what is
	/// typed first replaces it.
	class NumberField : public TextField {
	public:
		/// @param onChange called with each new number, while the events are read. isDone is false while the mouse moves, then true once it is
		/// let go, or when a typed number is kept.
		NumberField(const Font& font, double value, const NumberRange& range, std::function<void(double value, bool isDone)> onChange, const TextFieldStyle& style = {});

		[[nodiscard]] double value() const noexcept { return _value; }
		/// Changes the number, without calling onChange. Ignored while the user changes it.
		void setValue(double value);

		/// A number as it is shown: three digits after the point at most, and no 0 at the end.
		[[nodiscard]] static std::string format(double value);

	protected:
		bool onMousePressed(platform::MouseButton button, const math::Vec2& position) override;
		void onMouseDragged(const math::Vec2& position) override;
		void onMouseReleased(platform::MouseButton button, const math::Vec2& position) override;
		bool onKeyPressed(platform::Key key, const Modifiers& modifiers) override;
		bool onTextInput(char32_t character) override;
		void onFocusLost() override;
		[[nodiscard]] platform::Cursor cursor() const noexcept override;

	private:
		// The closest number that is allowed.
		[[nodiscard]] double allowed(double value) const noexcept;
		// What was typed, or _value if it is not a number.
		void keepTyped(const std::string& text);

		NumberRange _range;
		std::function<void(double, bool)> _onNumber;
		double _value;
		bool _isTyping{ false };	// it was opened by a click
		bool _isNew{ false };		// and nothing was typed yet: the first character replaces the number
		bool _isDragging{ false };	// the mouse moved far enough: it is not a click
		float _start{ 0.0f };		// where the button went down
		double _before{ 0.0 };		// the number then
	};
}
