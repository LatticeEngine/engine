#include "UI/CheckBox.h"

#include <cmath>

#include "UI/Canvas.h"
#include "UI/DrawList.h"

namespace lattice::ui {
	Rect CheckBox::square() const noexcept
	{
		return { rect().x, std::round(rect().y + (rect().height - _style.size) / 2.0f), _style.size, _style.size };
	}

	void CheckBox::onDraw(const Canvas& canvas)
	{
		const Rect place = square();
		canvas.list.addRect(place, isHovered() ? _style.hovered : _style.color);
		constexpr float kBorder = 4.0f;
		if (_on)
			canvas.list.addRect({ place.x + kBorder, place.y + kBorder, place.width - 2.0f * kBorder, place.height - 2.0f * kBorder }, _style.on);
	}

	bool CheckBox::onMousePressed(platform::MouseButton button, const math::Vec2& position)
	{
		return button == platform::MouseButton::Left && square().contains(position);
	}

	void CheckBox::onMouseReleased(platform::MouseButton /*button*/, const math::Vec2& position)
	{
		if (!square().contains(position))
			return;
		_on = !_on;
		if (_onChange)
			_onChange(_on);
	}
}
