#include "UI/Panel.h"

#include "UI/Canvas.h"
#include "UI/DrawList.h"

namespace lattice::ui {
	void Panel::onDraw(const Canvas& canvas)
	{
		canvas.list.addRect(rect(), _color);
	}

	bool Panel::onMousePressed(platform::MouseButton /*button*/, const math::Vec2& /*position*/)
	{
		return true;
	}

	bool Panel::onMouseWheel(float /*notches*/)
	{
		return true;
	}
}
