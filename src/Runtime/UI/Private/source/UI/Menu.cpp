#include "UI/Menu.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "UI/Canvas.h"
#include "UI/DrawList.h"
#include "UI/Font.h"

namespace lattice::ui {
	namespace {
		constexpr float kBorder = 1.0f;
		constexpr float kPadding = 12.0f;	// on the two sides of a text
		constexpr float kSmallestWidth = 120.0f;
	}

	Menu::Menu(const Font& font, const MenuStyle& style)
		: _font(&font), _style(style), _lineHeight(std::ceil(font.lineHeight(style.size)) + 6.0f)
	{
		setVisible(false);
	}

	void Menu::open(const math::Vec2& position, std::vector<std::string> lines, std::function<void(std::size_t)> onChosen)
	{
		_asked = position;
		_lines = std::move(lines);
		_onChosen = std::move(onChosen);
		_scroll = 0.0f;
		_mouse = { -1.0f, -1.0f };
		setVisible(!_lines.empty());
		onArrange();	// in the same frame: it can be clicked at once
	}

	void Menu::close() noexcept
	{
		setVisible(false);
	}

	void Menu::onArrange()
	{
		float width = kSmallestWidth;
		for (const std::string& line : _lines)
			width = std::max(width, std::ceil(_font->width(line, _style.size)) + 2.0f * (kPadding + kBorder));
		const float height = std::min(static_cast<float>(_lines.size()) * _lineHeight + 2.0f * kBorder, rect().height);
		// Moved to the left and up if it does not fit.
		_box = { std::max(rect().x, std::min(std::round(_asked.x), rect().x + rect().width - width)),
			std::max(rect().y, std::min(std::round(_asked.y), rect().y + rect().height - height)), width, height };
		_scroll = std::clamp(_scroll, 0.0f, std::max(0.0f, static_cast<float>(_lines.size()) * _lineHeight + 2.0f * kBorder - height));
	}

	Rect Menu::lineRect(std::size_t line) const noexcept
	{
		return { _box.x + kBorder, _box.y + kBorder + static_cast<float>(line) * _lineHeight - _scroll, _box.width - 2.0f * kBorder, _lineHeight };
	}

	std::optional<std::size_t> Menu::lineAt(const math::Vec2& position) const noexcept
	{
		if (!_box.contains(position))
			return {};
		const float line = std::floor((position.y - _box.y - kBorder + _scroll) / _lineHeight);
		if (line < 0.0f || line >= static_cast<float>(_lines.size()))
			return {};
		return static_cast<std::size_t>(line);
	}

	void Menu::onDraw(const Canvas& canvas)
	{
		canvas.list.addRect(_box, _style.border);
		const Rect inside{ _box.x + kBorder, _box.y + kBorder, _box.width - 2.0f * kBorder, _box.height - 2.0f * kBorder };
		canvas.list.addRect(inside, _style.color);
		canvas.list.pushClip(inside);
		const std::optional<std::size_t> hovered = lineAt(_mouse);
		for (std::size_t i = 0; i < _lines.size(); ++i)
		{
			const Rect place = lineRect(i);
			if (hovered == i)
				canvas.list.addRect(place, _style.hovered);
			canvas.list.addText(canvas.glyphs, *_font, _lines[i], { place.x + kPadding, place.y + 3.0f }, _style.size, _style.text);
		}
		canvas.list.popClip();
	}

	bool Menu::onMousePressed(platform::MouseButton /*button*/, const math::Vec2& position)
	{
		_mouse = position;
		if (!_box.contains(position))
			close();
		return true;
	}

	void Menu::onMouseReleased(platform::MouseButton /*button*/, const math::Vec2& position)
	{
		const std::optional<std::size_t> line = isOpen() ? lineAt(position) : std::nullopt;
		if (!line)
			return;
		close();
		if (const auto chosen = std::exchange(_onChosen, nullptr))
			chosen(*line);
	}

	bool Menu::onMouseWheel(float notches)
	{
		_scroll -= notches * 3.0f * _lineHeight;
		onArrange();
		return true;
	}
}
