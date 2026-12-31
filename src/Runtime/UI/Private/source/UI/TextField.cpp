#include "UI/TextField.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "Platform/Platform.h"
#include "Text/Utf8.h"
#include "UI/Canvas.h"
#include "UI/DrawList.h"
#include "UI/Font.h"
#include "UI/Shortcut.h"

namespace lattice::ui {
	TextField::TextField(const Font& font, std::string hint, std::function<void(const std::string&)> onChange, const TextFieldStyle& style)
		: _font(&font), _hint(std::move(hint)), _onChange(std::move(onChange)), _style(style)
	{
		setClipped(true);
	}

	void TextField::setText(std::string text)
	{
		_text = std::move(text);
		_kept = _text;
		_caret = _text.size();
	}

	void TextField::finish()
	{
		if (!_onDone || _text == _kept)
			return;
		_kept = _text;
		_onDone(std::string(_kept));	// a copy: it can call setText
	}

	void TextField::onFocusLost()
	{
		finish();
	}

	math::Vec2 TextField::onMeasure()
	{
		return { _style.width, _font->lineHeight(_style.text.size) + 2.0f * _style.padding };
	}

	void TextField::onDraw(const Canvas& canvas)
	{
		canvas.list.addRect(rect(), _style.color);
		if (isFocused())
			canvas.list.addRect({ rect().x, rect().y + rect().height - 2.0f, rect().width, 2.0f }, _style.focused);

		// The place of the next character must be seen, and there is no hole on the right of a long text.
		constexpr float kCaretWidth = 1.0f;
		const float room = std::max(0.0f, rect().width - 2.0f * _style.padding - kCaretWidth);
		const float caret = widthTo(_caret);
		_scroll = std::clamp(_scroll, std::max(0.0f, caret - room), caret);
		_scroll = std::min(_scroll, std::max(0.0f, widthTo(_text.size()) - room));

		const float lineHeight = _font->lineHeight(_style.text.size);
		const float left = rect().x + _style.padding;
		const float top = rect().y + (rect().height - lineHeight) / 2.0f;
		canvas.list.pushClip({ left, rect().y, room + kCaretWidth, rect().height });
		if (_text.empty())
			canvas.list.addText(canvas.glyphs, *_font, _hint, { left, top }, _style.text.size, _style.hint);
		else
			canvas.list.addText(canvas.glyphs, *_font, _text, { left - _scroll, top }, _style.text.size, _style.text.color);
		if (isFocused())
			canvas.list.addRect({ std::round(left + caret - _scroll), std::round(top), kCaretWidth, lineHeight }, _style.text.color);
		canvas.list.popClip();
	}

	bool TextField::onMousePressed(platform::MouseButton button, const math::Vec2& position)
	{
		if (button != platform::MouseButton::Left)
			return false;
		// Between the two characters that are the closest to the mouse.
		const float x = position.x - rect().x - _style.padding + _scroll;
		_caret = 0;
		while (_caret < _text.size())
		{
			const std::size_t next = after(_caret);
			if (x < (widthTo(_caret) + widthTo(next)) / 2.0f)
				break;
			_caret = next;
		}
		return true;
	}

	bool TextField::onKeyPressed(platform::Key key, const Modifiers& modifiers)
	{
		using platform::Key;
		if (key >= Key::F1 && key <= Key::F12)
			return false;	// they type nothing: the shortcuts of the program still work

		if (isShortcut(key, modifiers, "V"))
			insert(platform::clipboardText());
		else if (key == Key::Left)
			_caret = before(_caret);
		else if (key == Key::Right)
			_caret = after(_caret);
		else if (key == Key::Home)
			_caret = 0;
		else if (key == Key::End)
			_caret = _text.size();
		else if (key == Key::Backspace)
			remove(before(_caret), _caret);
		else if (key == Key::Delete)
			remove(_caret, after(_caret));
		else if (key == Key::Enter || key == Key::NumpadEnter)
			finish();
		else if (key == Key::Escape && _onDone)
			setText(_kept);	// it then loses the keyboard, with nothing new
		return true;	// even a letter: the game must not move while a text is typed
	}

	bool TextField::onTextInput(char32_t character)
	{
		std::string typed;
		text::appendCharacter(typed, character);
		insert(typed);
		return true;
	}

	std::size_t TextField::before(std::size_t place) const noexcept
	{
		// The bytes that follow the first one of a character are 10xxxxxx.
		while (place > 0)
			if ((static_cast<unsigned char>(_text[--place]) & 0xC0) != 0x80)
				break;
		return place;
	}

	std::size_t TextField::after(std::size_t place) const noexcept
	{
		if (place >= _text.size())
			return _text.size();
		++place;
		while (place < _text.size() && (static_cast<unsigned char>(_text[place]) & 0xC0) == 0x80)
			++place;
		return place;
	}

	float TextField::widthTo(std::size_t place) const noexcept
	{
		return _font->width(std::string_view(_text).substr(0, place), _style.text.size);
	}

	void TextField::insert(std::string_view text)
	{
		// On one line: what a paste brings can have several.
		std::string line(text);
		std::replace(line.begin(), line.end(), '\n', ' ');
		std::replace(line.begin(), line.end(), '\t', ' ');
		if (line.empty())
			return;
		_text.insert(_caret, line);
		_caret += line.size();
		changed();
	}

	void TextField::remove(std::size_t from, std::size_t to)
	{
		if (from == to)
			return;
		_text.erase(from, to - from);
		_caret = from;
		changed();
	}

	void TextField::changed()
	{
		if (_onChange)
			_onChange(_text);
	}
}
