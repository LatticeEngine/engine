#include "UI/LogLines.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

#include "Platform/Platform.h"
#include "UI/Canvas.h"
#include "UI/DrawList.h"
#include "UI/Font.h"
#include "UI/ScrollBar.h"
#include "UI/Shortcut.h"

namespace lattice::ui {
	namespace {
		constexpr float kColumnSpace = 12.0f;	// after the time and the category, in pixels
		constexpr float kMargin = 6.0f;			// on the left of the lines
		constexpr float kLinesPerNotch = 3.0f;

		char lowerCase(char character) noexcept
		{
			return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
		}

		// "2026-12-29 14:43:05.123" without its date: a run rarely lasts for days, and the copy has it.
		std::string_view timeOf(std::string_view timestamp) noexcept
		{
			const std::size_t space = timestamp.find(' ');
			return space == std::string_view::npos ? timestamp : timestamp.substr(space + 1);
		}
	}

	bool LogFilter::accepts(const logging::LogEntry& entry) const
	{
		if (!levels[static_cast<std::size_t>(entry.level)] || (category && *category != entry.category))
			return false;
		const auto found = std::search(entry.message.begin(), entry.message.end(), text.begin(), text.end(),
			[](char a, char b) { return lowerCase(a) == lowerCase(b); });
		return text.empty() || found != entry.message.end();
	}

	LogLines::LogLines(const Font& font, std::shared_ptr<const logging::LogHistory> history, const LogStyle& style)
		: _font(&font)
		, _history(std::move(history))
		, _style(style)
		, _bar(&addChild<ScrollBar>())
		, _lineHeight(std::ceil(font.lineHeight(style.size)))
		, _timeWidth(std::ceil(font.width("00:00:00.000", style.size)) + kColumnSpace)
		, _categoryWidth(std::ceil(font.width("RENDERER", style.size)) + kColumnSpace)	// the longest one
	{
		setClipped(true);
	}

	void LogLines::setFilter(LogFilter filter)
	{
		_filter = std::move(filter);
		_firstLine += _lines.size();
		_lines.clear();
		for (std::size_t i = 0; i < _entries.size(); ++i)
			addLines(_firstEntry + i);
		_selection.reset();
		_isFollowing = true;
		_placed = _bar->offset();
	}

	std::string_view LogLines::line(std::size_t index) const
	{
		const Line& line = _lines[index];
		return std::string_view(entryOf(line).message).substr(line.start, line.length);
	}

	std::string LogLines::selectedText() const
	{
		std::string text;
		if (!_selection)
			return text;
		const std::uint64_t first = std::max(std::min(_selection->from, _selection->to), _firstLine);
		const std::uint64_t end = std::min(std::max(_selection->from, _selection->to) + 1, _firstLine + _lines.size());
		for (std::uint64_t number = first; number < end; ++number)
		{
			const auto index = static_cast<std::size_t>(number - _firstLine);
			if (!text.empty())
				text += '\n';
			if (_lines[index].start == 0)
			{
				const logging::LogEntry& entry = entryOf(_lines[index]);
				text.append(entry.timestamp).append(" - [").append(toString(entry.level)).append("] - [").append(toString(entry.category)).append("] - ");
			}
			text += line(index);
		}
		return text;
	}

	const logging::LogEntry& LogLines::entryOf(const Line& line) const
	{
		return _entries[static_cast<std::size_t>(line.entry - _firstEntry)];
	}

	void LogLines::addLines(std::uint64_t entry)
	{
		const logging::LogEntry& added = _entries[static_cast<std::size_t>(entry - _firstEntry)];
		if (!_filter.accepts(added))
			return;
		const std::string_view message = added.message;
		std::size_t start = 0;
		while (true)
		{
			const std::size_t end = std::min(message.find('\n', start), message.size());
			_lines.push_back({ entry, start, end - start });
			// A last \n ends the message: there is no line after it.
			if (end + 1 >= message.size())
				return;
			start = end + 1;
		}
	}

	void LogLines::read()
	{
		_incoming.clear();
		_position = _history->copySince(_position, _incoming);
		for (logging::LogEntry& entry : _incoming)
		{
			_entries.push_back(std::move(entry));
			addLines(_firstEntry + _entries.size() - 1);
		}

		while (_entries.size() > _history->capacity())
		{
			_entries.pop_front();
			++_firstEntry;
		}
		std::size_t forgotten = 0;
		while (!_lines.empty() && _lines.front().entry < _firstEntry)
		{
			_lines.pop_front();
			++_firstLine;
			++forgotten;
		}
		// What the user reads must not move when lines above it go.
		if (!_isFollowing)
			_bar->scrollTo(_bar->offset() - static_cast<float>(forgotten) * _lineHeight);
	}

	math::Vec2 LogLines::onMeasure()
	{
		_bar->measure();
		if (_bar->offset() != _placed)	// the user moved it since the last frame
			_isFollowing = _bar->offset() >= _bar->last();
		read();
		return { 400.0f, 8.0f * _lineHeight };	// enough to be useful: most often it is given all the room there is
	}

	void LogLines::onArrange()
	{
		const float barWidth = _bar->desiredSize().x;
		_bar->arrange({ rect().x + rect().width - barWidth, rect().y, barWidth, rect().height });
		_bar->setRange(static_cast<float>(_lines.size()) * _lineHeight, rect().height);
		if (_isFollowing)
			_bar->scrollTo(_bar->last());
		_placed = _bar->offset();
	}

	void LogLines::onDraw(const Canvas& canvas)
	{
		canvas.list.pushClip({ rect().x, rect().y, rect().width - _bar->rect().width, rect().height });
		const float bottom = rect().y + rect().height;
		const float offset = std::round(_bar->offset());	// whole pixels, as the letters
		auto index = static_cast<std::size_t>(offset / _lineHeight);
		for (; index < _lines.size(); ++index)
		{
			const float y = rect().y + static_cast<float>(index) * _lineHeight - offset;
			if (y >= bottom)
				break;

			const std::uint64_t number = _firstLine + index;
			if (_selection && number >= std::min(_selection->from, _selection->to) && number <= std::max(_selection->from, _selection->to))
				canvas.list.addRect({ rect().x, y, rect().width, _lineHeight }, _style.selected);

			const Line& line = _lines[index];
			const logging::LogEntry& entry = entryOf(line);
			float x = rect().x + kMargin;
			if (line.start == 0)
			{
				canvas.list.addText(canvas.glyphs, *_font, timeOf(entry.timestamp), { x, y }, _style.size, _style.details);
				canvas.list.addText(canvas.glyphs, *_font, toString(entry.category), { x + _timeWidth, y }, _style.size, _style.details);
			}
			x += _timeWidth + _categoryWidth;
			canvas.list.addText(canvas.glyphs, *_font, this->line(index), { x, y }, _style.size, _style.levels[static_cast<std::size_t>(entry.level)]);
		}
		canvas.list.popClip();
	}

	std::ptrdiff_t LogLines::lineAt(float y) const noexcept
	{
		return static_cast<std::ptrdiff_t>(std::floor((y - rect().y + std::round(_bar->offset())) / _lineHeight));
	}

	void LogLines::show(std::size_t index) noexcept
	{
		const float top = static_cast<float>(index) * _lineHeight;
		if (top < _bar->offset())
			_bar->scrollTo(top);
		else if (top + _lineHeight > _bar->offset() + rect().height)
			_bar->scrollTo(top + _lineHeight - rect().height);
	}

	bool LogLines::onMousePressed(platform::MouseButton button, const math::Vec2& position)
	{
		if (button != platform::MouseButton::Left)
			return false;
		_selection.reset();
		const std::ptrdiff_t index = lineAt(position.y);
		if (index >= 0 && index < std::ssize(_lines))
		{
			const std::uint64_t number = _firstLine + static_cast<std::uint64_t>(index);
			_selection = Selection{ number, number };
		}
		return true;
	}

	void LogLines::onMouseDragged(const math::Vec2& position)
	{
		if (!_selection || _lines.empty())
			return;
		// Outside, the lines come: one for each move of the mouse.
		const float inside = std::clamp(position.y, rect().y - _lineHeight, rect().y + rect().height + _lineHeight - 1.0f);
		const auto index = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(lineAt(inside), 0, std::ssize(_lines) - 1));
		_selection->to = _firstLine + index;
		show(index);
	}

	bool LogLines::onMouseWheel(float notches)
	{
		_bar->scrollTo(_bar->offset() - notches * kLinesPerNotch * _lineHeight);
		return true;	// even at the end: what is behind must not move
	}

	bool LogLines::onKeyPressed(platform::Key key, const Modifiers& modifiers)
	{
		using platform::Key;
		if (isShortcut(key, modifiers, "C"))
		{
			if (const std::string text = selectedText(); !text.empty())
				platform::setClipboardText(text);
			return true;
		}
		if (isShortcut(key, modifiers, "A"))
		{
			if (!_lines.empty())
				_selection = Selection{ _firstLine, _firstLine + _lines.size() - 1 };
			return true;
		}

		switch (key)
		{
		case Key::Up: _bar->scrollTo(_bar->offset() - _lineHeight); return true;
		case Key::Down: _bar->scrollTo(_bar->offset() + _lineHeight); return true;
		case Key::PageUp: _bar->scrollTo(_bar->offset() - rect().height); return true;
		case Key::PageDown: _bar->scrollTo(_bar->offset() + rect().height); return true;
		case Key::Home: _bar->scrollTo(0.0f); return true;
		case Key::End: _bar->scrollTo(_bar->last()); return true;
		default: return false;
		}
	}
}
