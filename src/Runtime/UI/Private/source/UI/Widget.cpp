#include "UI/Widget.h"

#include <algorithm>

#include "UI/Canvas.h"
#include "UI/DrawList.h"
#include "UI/Interface.h"

namespace lattice::ui {
	void Widget::removeChildren()
	{
		const Widget* root = this;
		while (root->_parent != nullptr)
			root = root->_parent;
		if (root->_interface != nullptr)
			root->_interface->forgetBelow(*this);
		_children.clear();
	}

	math::Vec2 Widget::measure()
	{
		_desiredSize = onMeasure();
		return _desiredSize;
	}

	void Widget::arrange(const Rect& rect)
	{
		_rect = rect;	// first: onArrange reads it
		onArrange();
	}

	Widget* Widget::widgetAt(const math::Vec2& position) noexcept
	{
		if (!_visible || !_rect.contains(position))
			return nullptr;
		// The last child is drawn over the others: it is asked first.
		for (auto child = _children.rbegin(); child != _children.rend(); ++child)
			if (Widget* const found = (*child)->widgetAt(position))
				return found;
		return this;
	}

	void Widget::draw(const Canvas& canvas)
	{
		if (!_visible)
			return;
		if (_clipped)
			canvas.list.pushClip(_rect);
		onDraw(canvas);
		for (const std::unique_ptr<Widget>& child : _children)
			child->draw(canvas);
		if (_clipped)
			canvas.list.popClip();
	}

	math::Vec2 Widget::onMeasure()
	{
		math::Vec2 size(0.0f, 0.0f);
		for (const std::unique_ptr<Widget>& child : _children)
		{
			const math::Vec2 wanted = child->measure();
			size.x = std::max(size.x, wanted.x);
			size.y = std::max(size.y, wanted.y);
		}
		return size;
	}

	void Widget::onArrange()
	{
		for (const std::unique_ptr<Widget>& child : _children)
			child->arrange(_rect);
	}

	void Widget::onDraw(const Canvas& /*canvas*/)
	{
	}

	bool Widget::onMousePressed(platform::MouseButton /*button*/, const math::Vec2& /*position*/)
	{
		return false;
	}

	void Widget::onMouseReleased(platform::MouseButton /*button*/, const math::Vec2& /*position*/)
	{
	}

	void Widget::onMouseDragged(const math::Vec2& /*position*/)
	{
	}

	void Widget::onMouseMoved(const math::Vec2& /*position*/)
	{
	}

	bool Widget::onMouseWheel(float /*notches*/)
	{
		return false;
	}

	bool Widget::onKeyPressed(platform::Key /*key*/, const Modifiers& /*modifiers*/)
	{
		return false;
	}

	void Widget::onFocusLost()
	{
	}

	bool Widget::onTextInput(char32_t /*character*/)
	{
		return false;
	}
}
