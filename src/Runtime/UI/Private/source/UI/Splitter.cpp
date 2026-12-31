#include "UI/Splitter.h"

#include <algorithm>
#include <cmath>

#include "LatticeAssert.h"
#include "UI/Canvas.h"
#include "UI/DrawList.h"

namespace lattice::ui {
	math::Vec2 Splitter::onMeasure()
	{
		LATTICE_ASSERT(children().size() == 2, Core, "a Splitter needs two children");
		const math::Vec2 first = children()[0]->measure();
		const math::Vec2 second = children()[1]->measure();
		if (_direction == Direction::Right)
			return { first.x + _style.border + second.x, std::max(first.y, second.y) };
		return { std::max(first.x, second.x), first.y + _style.border + second.y };
	}

	float Splitter::fittedSize() const noexcept
	{
		const float room = std::max(0.0f, along(rect().width, rect().height) - _style.border);
		// Both have at least kSmallest, or half of the room each if there is not enough.
		const float smallest = std::min(kSmallest, room / 2.0f);
		return std::round(std::clamp(_size, smallest, room - smallest));
	}

	float Splitter::borderStart() const noexcept
	{
		return _sized == Side::First ? fittedSize() : along(rect().width, rect().height) - fittedSize() - _style.border;
	}

	void Splitter::onArrange()
	{
		const Rect& place = rect();
		const float start = std::max(0.0f, borderStart());
		const float end = start + _style.border;
		if (_direction == Direction::Right)
		{
			children()[0]->arrange({ place.x, place.y, start, place.height });
			children()[1]->arrange({ place.x + end, place.y, std::max(0.0f, place.width - end), place.height });
		}
		else
		{
			children()[0]->arrange({ place.x, place.y, place.width, start });
			children()[1]->arrange({ place.x, place.y + end, place.width, std::max(0.0f, place.height - end) });
		}
	}

	void Splitter::onDraw(const Canvas& canvas)
	{
		// The mouse over a child is over the Splitter too: only the border must light up.
		const bool isActive = isPressed() || (isHovered() && !children()[0]->isHovered() && !children()[1]->isHovered());
		const float start = borderStart();
		const Rect border = _direction == Direction::Right ? Rect{ rect().x + start, rect().y, _style.border, rect().height }
			: Rect{ rect().x, rect().y + start, rect().width, _style.border };
		canvas.list.addRect(border, isActive ? _style.active : _style.color);
	}

	bool Splitter::onMousePressed(platform::MouseButton button, const math::Vec2& position)
	{
		// A click that a child left also comes here.
		const float inBorder = along(position.x - rect().x, position.y - rect().y) - borderStart();
		if (button != platform::MouseButton::Left || inBorder < 0.0f || inBorder >= _style.border)
			return false;
		_grab = inBorder;
		return true;
	}

	void Splitter::onMouseDragged(const math::Vec2& position)
	{
		const float start = along(position.x - rect().x, position.y - rect().y) - _grab;
		_size = _sized == Side::First ? start : along(rect().width, rect().height) - start - _style.border;
		_size = fittedSize();	// it stops at the limits: coming back moves it at once
	}

	platform::Cursor Splitter::cursor() const noexcept
	{
		return _direction == Direction::Right ? platform::Cursor::ResizeHorizontal : platform::Cursor::ResizeVertical;
	}
}
