#include "UI/Dialog.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "UI/Canvas.h"
#include "UI/DrawList.h"
#include "UI/Font.h"

namespace lattice::ui {
	namespace {
		constexpr float kPadding = 20.0f;
		constexpr float kButtonPadding = 14.0f;	// on the two sides of its text
		constexpr float kBetween = 8.0f;
		constexpr float kSmallestButton = 80.0f;
	}

	void Dialog::ask(const std::string& text, std::vector<std::string> answers, std::function<void(std::size_t)> onAnswer)
	{
		_lines.clear();
		for (std::size_t start = 0; start <= text.size();)
		{
			const std::size_t end = std::min(text.find('\n', start), text.size());
			_lines.push_back(text.substr(start, end - start));
			start = end + 1;
		}
		_answers = std::move(answers);
		_onAnswer = std::move(onAnswer);
		_pressed.reset();
		_mouse = { -1.0f, -1.0f };
		setVisible(true);
		onArrange();	// in the same frame: it can be answered at once
	}

	void Dialog::answer(std::size_t index)
	{
		if (!isOpen() || index >= _answers.size())
			return;
		setVisible(false);
		if (const auto onAnswer = std::exchange(_onAnswer, nullptr))
			onAnswer(index);
	}

	void Dialog::onArrange()
	{
		const float lineHeight = std::ceil(_font->lineHeight(_style.size));
		const float buttonHeight = lineHeight + 12.0f;
		std::vector<float> widths;
		float buttons = -kBetween;
		for (const std::string& answer : _answers)
		{
			widths.push_back(std::max(kSmallestButton, std::ceil(_font->width(answer, _style.size)) + 2.0f * kButtonPadding));
			buttons += widths.back() + kBetween;
		}
		float width = buttons;
		for (const std::string& line : _lines)
			width = std::max(width, std::ceil(_font->width(line, _style.size)));
		width += 2.0f * kPadding;
		const float height = 3.0f * kPadding + static_cast<float>(_lines.size()) * lineHeight + buttonHeight;
		_box = { std::round(rect().x + (rect().width - width) / 2.0f), std::round(rect().y + (rect().height - height) / 2.0f), width, height };

		_buttons.clear();
		float x = _box.x + _box.width - kPadding - buttons;	// on the right
		for (const float button : widths)
		{
			_buttons.push_back({ x, _box.y + _box.height - kPadding - buttonHeight, button, buttonHeight });
			x += button + kBetween;
		}
	}

	std::optional<std::size_t> Dialog::buttonAt(const math::Vec2& position) const noexcept
	{
		for (std::size_t i = 0; i < _buttons.size(); ++i)
			if (_buttons[i].contains(position))
				return i;
		return {};
	}

	void Dialog::onDraw(const Canvas& canvas)
	{
		canvas.list.addRect(rect(), _style.behind);
		canvas.list.addRect({ _box.x - 1.0f, _box.y - 1.0f, _box.width + 2.0f, _box.height + 2.0f }, _style.border);
		canvas.list.addRect(_box, _style.color);
		const float lineHeight = std::ceil(_font->lineHeight(_style.size));
		for (std::size_t i = 0; i < _lines.size(); ++i)
			canvas.list.addText(canvas.glyphs, *_font, _lines[i], { _box.x + kPadding, _box.y + kPadding + static_cast<float>(i) * lineHeight }, _style.size, _style.text);

		const std::optional<std::size_t> hovered = buttonAt(_mouse);
		for (std::size_t i = 0; i < _buttons.size(); ++i)
		{
			canvas.list.addRect(_buttons[i], hovered == i ? _style.hovered : _style.button);
			const float width = _font->width(_answers[i], _style.size);
			canvas.list.addText(canvas.glyphs, *_font, _answers[i], { _buttons[i].x + (_buttons[i].width - width) / 2.0f, _buttons[i].y + 6.0f }, _style.size, _style.text);
		}
	}

	bool Dialog::onMousePressed(platform::MouseButton button, const math::Vec2& position)
	{
		_mouse = position;
		_pressed = button == platform::MouseButton::Left ? buttonAt(position) : std::nullopt;
		return true;
	}

	void Dialog::onMouseReleased(platform::MouseButton /*button*/, const math::Vec2& position)
	{
		const std::optional<std::size_t> pressed = std::exchange(_pressed, std::nullopt);
		if (pressed && buttonAt(position) == pressed)
			answer(*pressed);
	}

	bool Dialog::onMouseWheel(float /*notches*/)
	{
		return true;
	}
}
