#include "UI/NumberField.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <utility>

namespace lattice::ui {
	namespace {
		constexpr float kSmallestDrag = 3.0f;	// in pixels: a hand moves a little during a click
	}

	NumberField::NumberField(const Font& font, double value, const NumberRange& range, std::function<void(double, bool)> onChange, const TextFieldStyle& style)
		: TextField(font, {}, {}, style), _range(range), _onNumber(std::move(onChange)), _value(value)
	{
		TextField::setText(format(_value));
		setOnDone([this](const std::string& text) { keepTyped(text); });
	}

	std::string NumberField::format(double value)
	{
		std::string text = std::format("{:.3f}", value);
		text.erase(text.find_last_not_of('0') + 1);
		if (text.back() == '.')
			text.pop_back();
		return text == "-0" ? "0" : text;
	}

	void NumberField::setValue(double value)
	{
		if (_isTyping || _isDragging || value == _value)
			return;
		_value = value;
		TextField::setText(format(_value));
	}

	double NumberField::allowed(double value) const noexcept
	{
		if (_range.isWhole)
			value = std::round(value);
		return std::clamp(value, _range.min, _range.max);
	}

	void NumberField::keepTyped(const std::string& text)
	{
		std::string number = text;
		std::replace(number.begin(), number.end(), ',', '.');	// as on the numeric keypad of a French keyboard
		std::erase(number, ' ');
		double typed = 0.0;
		const char* const end = number.data() + number.size();
		const auto [stop, error] = std::from_chars(number.data(), end, typed);
		if (error == std::errc() && stop == end && std::isfinite(typed))
		{
			_value = allowed(typed);
			if (_onNumber)
				_onNumber(_value, true);
		}
		TextField::setText(format(_value));	// as it is kept, or as it was
	}

	bool NumberField::onMousePressed(platform::MouseButton button, const math::Vec2& position)
	{
		if (button != platform::MouseButton::Left)
			return false;
		if (_isTyping)
		{
			_isNew = false;
			return TextField::onMousePressed(button, position);
		}
		_start = position.x;
		_before = _value;
		return true;
	}

	void NumberField::onMouseDragged(const math::Vec2& position)
	{
		if (_isTyping)
			return;
		const float moved = position.x - _start;
		if (!_isDragging && std::abs(moved) < kSmallestDrag)
			return;
		_isDragging = true;
		const double step = std::max(_range.step, std::abs(_before) * 0.005);
		const double value = allowed(_before + static_cast<double>(moved) * step);
		if (value == _value)
			return;
		_value = value;
		TextField::setText(format(_value));
		if (_onNumber)
			_onNumber(_value, false);
	}

	void NumberField::onMouseReleased(platform::MouseButton /*button*/, const math::Vec2& /*position*/)
	{
		if (_isDragging)
		{
			_isDragging = false;
			if (_onNumber)
				_onNumber(_value, true);
		}
		else if (!_isTyping)
			_isTyping = _isNew = true;
	}

	bool NumberField::onKeyPressed(platform::Key key, const Modifiers& modifiers)
	{
		if (!_isTyping)
			return false;
		if (_isNew && (key == platform::Key::Backspace || key == platform::Key::Delete))
			TextField::remove(0, text().size());
		_isNew = false;
		const bool taken = TextField::onKeyPressed(key, modifiers);
		if (key == platform::Key::Enter || key == platform::Key::NumpadEnter)
			_isNew = true;	// what is typed next is another number
		return taken;
	}

	bool NumberField::onTextInput(char32_t character)
	{
		if (!_isTyping)
			return false;
		if (_isNew)
			TextField::remove(0, text().size());
		_isNew = false;
		return TextField::onTextInput(character);
	}

	void NumberField::onFocusLost()
	{
		TextField::onFocusLost();
		_isTyping = _isNew = false;
		_isDragging = false;
	}

	platform::Cursor NumberField::cursor() const noexcept
	{
		return _isTyping ? platform::Cursor::Text : platform::Cursor::ResizeHorizontal;
	}
}
