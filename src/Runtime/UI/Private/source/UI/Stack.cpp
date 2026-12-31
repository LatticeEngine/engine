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
		for (const std::unique_ptr<Widget>& child : children())
		{
			const math::Vec2& wanted = child->desiredSize();
			if (_direction == Direction::Down)
			{
				child->arrange({ x, y, width, wanted.y });
				y += wanted.y + _space.between;
			}
			else
			{
				child->arrange({ x, y, wanted.x, height });
				x += wanted.x + _space.between;
			}
		}
	}
}
