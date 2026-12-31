#include "UI/Stack.h"

#include <algorithm>

namespace lattice::ui {
	math::Vec2 Stack::onMeasure()
	{
		float along = 0.0f;		// the sum, in the direction of the stack
		float across = 0.0f;	// the largest, in the other one
		for (const std::unique_ptr<Widget>& child : children())
		{
			const math::Vec2 wanted = child->measure();
			along += _direction == Direction::Down ? wanted.y : wanted.x;
			across = std::max(across, _direction == Direction::Down ? wanted.x : wanted.y);
		}
		if (!children().empty())
			along += _space.between * static_cast<float>(children().size() - 1);

		along += 2.0f * _space.padding;
		across += 2.0f * _space.padding;
		return _direction == Direction::Down ? math::Vec2(across, along) : math::Vec2(along, across);
	}

	void Stack::onArrange()
	{
		float x = rect().x + _space.padding;	// the top left corner of the next child
		float y = rect().y + _space.padding;
		const float width = std::max(0.0f, rect().width - 2.0f * _space.padding);	// inside the padding
		const float height = std::max(0.0f, rect().height - 2.0f * _space.padding);

		// What the children that fill share: all the room, less the others and the space between them.
		const bool isDown = _direction == Direction::Down;
		float left = isDown ? height : width;
		int filling = 0;
		for (const std::unique_ptr<Widget>& child : children())
		{
			if (child->isFilling())
				++filling;
			else
				left -= isDown ? child->desiredSize().y : child->desiredSize().x;
		}
		if (!children().empty())
			left -= _space.between * static_cast<float>(children().size() - 1);
		const float share = filling > 0 ? std::max(0.0f, left / static_cast<float>(filling)) : 0.0f;

		for (const std::unique_ptr<Widget>& child : children())
		{
			const math::Vec2& wanted = child->desiredSize();
			if (isDown)
			{
				const float along = child->isFilling() ? share : wanted.y;
				child->arrange({ x, y, width, along });
				y += along + _space.between;
			}
			else
			{
				const float along = child->isFilling() ? share : wanted.x;
				child->arrange({ x, y, along, height });
				x += along + _space.between;
			}
		}
	}
}
