#include "UI/Pinned.h"

namespace lattice::ui {
	Widget* Pinned::widgetAt(const math::Vec2& position) noexcept
	{
		Widget* const found = Widget::widgetAt(position);
		return found == this ? nullptr : found;
	}

	math::Vec2 Pinned::onMeasure()
	{
		const math::Vec2 size = Widget::onMeasure();	// the largest child
		return { size.x + 2.0f * _margin, size.y + 2.0f * _margin };
	}

	void Pinned::onArrange()
	{
		const bool isRight = _corner == Corner::TopRight || _corner == Corner::BottomRight;
		const bool isBottom = _corner == Corner::BottomLeft || _corner == Corner::BottomRight;
		for (const std::unique_ptr<Widget>& child : children())
		{
			const math::Vec2& size = child->desiredSize();
			const float x = isRight ? rect().x + rect().width - _margin - size.x : rect().x + _margin;
			const float y = isBottom ? rect().y + rect().height - _margin - size.y : rect().y + _margin;
			child->arrange({ x, y, size.x, size.y });
		}
	}
}
