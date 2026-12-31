#include "UI/Tree.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

#include "UI/Canvas.h"
#include "UI/DrawList.h"
#include "UI/Font.h"
#include "UI/ScrollBar.h"

namespace lattice::ui {
	namespace {
		constexpr float kMargin = 6.0f;			// on the left
		constexpr float kArrow = 16.0f;			// the room of an arrow
		constexpr float kLinesPerNotch = 3.0f;
		constexpr float kSmallestDrag = 5.0f;	// in pixels: a hand moves a little during a click
		constexpr double kDoubleClick = 0.4;	// the longest time between its two clicks, in seconds

		double now()
		{
			return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
		}
	}

	Tree::Tree(const Font& font, TreeEvents events, bool isOpen, const TreeStyle& style)
		: _font(&font), _events(std::move(events)), _style(style), _bar(&addChild<ScrollBar>()),
		_lineHeight(std::ceil(font.lineHeight(style.size)) + 4.0f), _isOpenByDefault(isOpen)
	{
		setClipped(true);
	}

	void Tree::setItems(std::vector<TreeItem> items)
	{
		_items = std::move(items);
		std::unordered_set<std::uint64_t> ids;
		for (const TreeItem& item : _items)
			ids.insert(item.id);
		std::erase_if(_toggled, [&ids](std::uint64_t id) { return !ids.contains(id); });
		if (_selected && !ids.contains(*_selected))
			_selected.reset();
		updateLines();
	}

	bool Tree::hasChildren(std::size_t item) const noexcept
	{
		return item + 1 < _items.size() && _items[item + 1].depth > _items[item].depth;
	}

	void Tree::updateLines()
	{
		_lines.clear();
		std::optional<std::uint32_t> hiddenBelow;	// the depth of the closed item that hides those that follow
		for (std::size_t i = 0; i < _items.size(); ++i)
		{
			if (hiddenBelow && _items[i].depth > *hiddenBelow)
				continue;
			hiddenBelow.reset();
			_lines.push_back(i);
			if (!isOpen(_items[i].id))
				hiddenBelow = _items[i].depth;
		}
	}

	void Tree::setOpen(std::uint64_t id, bool open)
	{
		if (open == _isOpenByDefault)
			_toggled.erase(id);
		else
			_toggled.insert(id);
		updateLines();
	}

	std::optional<std::size_t> Tree::parentOf(std::size_t item) const noexcept
	{
		for (std::size_t i = item; i-- > 0;)
			if (_items[i].depth < _items[item].depth)
				return i;
		return {};
	}

	void Tree::select(std::optional<std::uint64_t> id)
	{
		_selected.reset();
		if (!id)
			return;
		const auto found = std::find_if(_items.begin(), _items.end(), [&id](const TreeItem& item) { return item.id == *id; });
		if (found == _items.end())
			return;
		_selected = id;
		for (auto parent = parentOf(static_cast<std::size_t>(found - _items.begin())); parent; parent = parentOf(*parent))
			setOpen(_items[*parent].id, true);
		if (const auto line = lineOf(*id))
			show(*line);
	}

	void Tree::choose(std::optional<std::uint64_t> id)
	{
		if (id == _selected)
			return;
		_selected = id;
		if (_events.onSelected)
			_events.onSelected(id);
	}

	Rect Tree::lineRect(std::size_t line) const noexcept
	{
		return { rect().x, rect().y + static_cast<float>(line) * _lineHeight - std::round(_bar->offset()), std::max(0.0f, rect().width - _bar->rect().width), _lineHeight };
	}

	std::optional<std::size_t> Tree::lineAt(const math::Vec2& position) const noexcept
	{
		const float line = std::floor((position.y - rect().y + std::round(_bar->offset())) / _lineHeight);
		if (line < 0.0f || line >= static_cast<float>(_lines.size()))
			return {};
		return static_cast<std::size_t>(line);
	}

	std::optional<std::size_t> Tree::lineOf(std::uint64_t id) const noexcept
	{
		for (std::size_t line = 0; line < _lines.size(); ++line)
			if (_items[_lines[line]].id == id)
				return line;
		return {};
	}

	void Tree::show(std::size_t line) noexcept
	{
		// The range of the last frame: what was added since is not in it yet.
		_bar->setRange(static_cast<float>(_lines.size()) * _lineHeight, rect().height);
		const float top = static_cast<float>(line) * _lineHeight;
		if (top < _bar->offset())
			_bar->scrollTo(top);
		else if (top + _lineHeight > _bar->offset() + rect().height)
			_bar->scrollTo(top + _lineHeight - rect().height);
	}

	std::optional<Tree::Drop> Tree::dropAt(const math::Vec2& position) const noexcept
	{
		if (!_events.onMoved || !_dragged || !rect().contains(position))
			return {};
		const std::optional<std::size_t> line = lineAt(position);
		if (!line)
			return {};
		// Not on itself, nor on what is inside it.
		for (std::optional<std::size_t> item = _lines[*line]; item; item = parentOf(*item))
			if (_items[*item].id == *_dragged)
				return {};
		const float inLine = (position.y - lineRect(*line).y) / _lineHeight;
		return Drop{ *line, inLine < 0.25f ? TreePlace::Before : inLine > 0.75f ? TreePlace::After : TreePlace::Inside };
	}

	math::Vec2 Tree::onMeasure()
	{
		_bar->measure();
		return { 200.0f, 6.0f * _lineHeight };	// enough to be useful: most often it is given all the room there is
	}

	void Tree::onArrange()
	{
		const float barWidth = std::min(_bar->desiredSize().x, rect().width);
		_bar->arrange({ rect().x + rect().width - barWidth, rect().y, barWidth, rect().height });
		_bar->setRange(static_cast<float>(_lines.size()) * _lineHeight, rect().height);
	}

	void Tree::onDraw(const Canvas& canvas)
	{
		canvas.list.pushClip({ rect().x, rect().y, std::max(0.0f, rect().width - _bar->rect().width), rect().height });
		const std::optional<std::size_t> hovered = isHovered() && !_bar->isHovered() && !_isDragging ? lineAt(_mouse) : std::nullopt;
		const std::optional<Drop> drop = _isDragging ? dropAt(_mouse) : std::nullopt;
		for (auto line = static_cast<std::size_t>(std::round(_bar->offset()) / _lineHeight); line < _lines.size(); ++line)
		{
			const Rect place = lineRect(line);
			if (place.y >= rect().y + rect().height)
				break;
			const TreeItem& item = _items[_lines[line]];
			if (item.id == _selected)
				canvas.list.addRect(place, _style.selected);
			else if (hovered == line)
				canvas.list.addRect(place, _style.hovered);

			const float x = place.x + kMargin + static_cast<float>(item.depth) * _style.indent;
			const float middle = place.y + _lineHeight / 2.0f;
			if (hasChildren(_lines[line]))
			{
				if (isOpen(item.id))
					canvas.list.addTriangle({ x, middle - 2.5f }, { x + 9.0f, middle - 2.5f }, { x + 4.5f, middle + 3.5f }, _style.dim);
				else
					canvas.list.addTriangle({ x + 2.0f, middle - 4.5f }, { x + 8.0f, middle }, { x + 2.0f, middle + 4.5f }, _style.dim);
			}
			canvas.list.addText(canvas.glyphs, *_font, item.text, { x + kArrow, place.y + 2.0f }, _style.size, item.isDim ? _style.dim : _style.text);

			if (drop && drop->line == line)
			{
				if (drop->place == TreePlace::Inside)
				{
					canvas.list.addRect({ place.x, place.y, place.width, 1.0f }, _style.target);
					canvas.list.addRect({ place.x, place.y + place.height - 1.0f, place.width, 1.0f }, _style.target);
				}
				else
					canvas.list.addRect({ x, drop->place == TreePlace::Before ? place.y : place.y + place.height - 2.0f, place.width, 2.0f }, _style.target);
			}
		}
		canvas.list.popClip();
	}

	bool Tree::onMousePressed(platform::MouseButton button, const math::Vec2& position)
	{
		if (button == platform::MouseButton::Middle)
			return false;
		_mouse = _start = position;
		_dragged.reset();
		const std::optional<std::size_t> line = lineAt(position);
		if (!line)
		{
			choose({});
			return true;
		}
		const std::size_t item = _lines[*line];
		const std::uint64_t id = _items[item].id;
		if (button == platform::MouseButton::Left && hasChildren(item))
		{
			const float arrow = rect().x + kMargin + static_cast<float>(_items[item].depth) * _style.indent;
			if (position.x >= arrow - 3.0f && position.x < arrow + kArrow - 3.0f)
			{
				setOpen(id, !isOpen(id));
				_lastClicked.reset();
				return true;
			}
		}
		if (button == platform::MouseButton::Left)
			_dragged = id;
		choose(id);
		return true;
	}

	void Tree::onMouseDragged(const math::Vec2& position)
	{
		_mouse = position;
		if (_dragged && std::abs(position.x - _start.x) + std::abs(position.y - _start.y) >= kSmallestDrag)
			_isDragging = true;
	}

	void Tree::onMouseReleased(platform::MouseButton button, const math::Vec2& position)
	{
		_mouse = position;
		const std::optional<std::uint64_t> dragged = std::exchange(_dragged, std::nullopt);
		if (button == platform::MouseButton::Right)
		{
			if (_events.onMenu && rect().contains(position))
				_events.onMenu(_selected, position);
			return;
		}
		if (std::exchange(_isDragging, false))
		{
			_dragged = dragged;	// for dropAt
			const std::optional<Drop> drop = dropAt(position);
			_dragged.reset();
			_lastClicked.reset();
			if (drop)
				_events.onMoved(*dragged, _items[_lines[drop->line]].id, drop->place);
			else if (!rect().contains(position) && _events.onDroppedOutside)
				_events.onDroppedOutside(*dragged, position);
			return;
		}
		if (!dragged)
			return;
		const double time = now();
		const bool isDouble = _lastClicked == dragged && time - _lastClick < kDoubleClick;
		_lastClick = time;
		_lastClicked = isDouble ? std::nullopt : dragged;
		if (isDouble && _events.onOpened)
			_events.onOpened(*dragged);
	}

	bool Tree::onMouseWheel(float notches)
	{
		_bar->scrollTo(_bar->offset() - notches * kLinesPerNotch * _lineHeight);
		return true;
	}

	bool Tree::onKeyPressed(platform::Key key, const Modifiers& modifiers)
	{
		using platform::Key;
		if (modifiers.control || _lines.empty())
			return false;
		const std::optional<std::size_t> line = _selected ? lineOf(*_selected) : std::nullopt;
		const auto go = [this](std::size_t to) {
			show(to);
			choose(_items[_lines[to]].id);
		};
		switch (key)
		{
		case Key::Up: go(line && *line > 0 ? *line - 1 : 0); return true;
		case Key::Down: go(line ? std::min(*line + 1, _lines.size() - 1) : 0); return true;
		case Key::Home: go(0); return true;
		case Key::End: go(_lines.size() - 1); return true;
		case Key::Right:
			if (line && hasChildren(_lines[*line]))
			{
				if (isOpen(*_selected))
					go(*line + 1);
				else
					setOpen(*_selected, true);
			}
			return true;
		case Key::Left:
			if (line && hasChildren(_lines[*line]) && isOpen(*_selected))
				setOpen(*_selected, false);
			else if (line)
			{
				if (const auto parent = parentOf(_lines[*line]))
					go(*lineOf(_items[*parent].id));
			}
			return true;
		case Key::Enter:
			if (_selected && _events.onOpened)
				_events.onOpened(*_selected);
			return true;
		default:
			return false;
		}
	}
}
