#include "UI/ScrollBar.h"

#include <algorithm>

#include "UI/Canvas.h"
#include "UI/DrawList.h"

namespace lattice::ui {
	namespace {
		constexpr float kSmallestThumb = 24.0f;	// in pixels: it must be easy to catch
	}

	void ScrollBar::setRange(float content, float page) noexcept
	{
		_content = content;
		_page = page;
		scrollTo(_offset);
	}

	void ScrollBar::scrollTo(float offset) noexcept
	{
		_offset = std::clamp(offset, 0.0f, last());
	}

	float ScrollBar::last() const noexcept
	{
		return std::max(0.0f, _content - _page);
	}

	Rect ScrollBar::thumb() const noexcept
	{
		if (!(last() > 0.0f))
			return {};
		// As high beside the bar as what is seen beside everything.
		const float height = std::min(std::max(kSmallestThumb, rect().height * _page / _content), rect().height);
		return { rect().x, rect().y + (rect().height - height) * _offset / last(), rect().width, height };
	}

	math::Vec2 ScrollBar::onMeasure()
	{
		return { _style.width, 0.0f };
	}

	void ScrollBar::onDraw(const Canvas& canvas)
	{
		const Rect place = thumb();
		if (place.isEmpty())
			return;
		canvas.list.addRect(rect(), _style.track);
		canvas.list.addRect(place, isHovered() || isPressed() ? _style.active : _style.thumb);
	}

	bool ScrollBar::onMousePressed(platform::MouseButton button, const math::Vec2& position)
	{
		if (button != platform::MouseButton::Left)
			return false;
		const Rect place = thumb();
		// Beside the thumb: its middle comes under the mouse.
		_grab = place.contains(position) ? position.y - place.y : place.height / 2.0f;
		onMouseDragged(position);
		return true;
	}

	void ScrollBar::onMouseDragged(const math::Vec2& position)
	{
		const float room = rect().height - thumb().height;	// how far the thumb can go
		if (last() > 0.0f && room > 0.0f)
			scrollTo((position.y - _grab - rect().y) / room * last());
	}
}
