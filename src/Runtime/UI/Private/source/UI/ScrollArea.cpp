#include "UI/ScrollArea.h"

#include <algorithm>
#include <cmath>

#include "UI/ScrollBar.h"

namespace lattice::ui {
	namespace {
		constexpr float kPixelsPerNotch = 60.0f;
	}

	ScrollArea::ScrollArea()
		: _content(&addChild<Widget>()), _bar(&addChild<ScrollBar>())
	{
		setClipped(true);
	}

	void ScrollArea::scrollToTop() noexcept
	{
		_bar->scrollTo(0.0f);
	}

	math::Vec2 ScrollArea::onMeasure()
	{
		const math::Vec2 content = _content->measure();
		return { content.x + _bar->measure().x, content.y };
	}

	void ScrollArea::onArrange()
	{
		const float barWidth = std::min(_bar->desiredSize().x, rect().width);
		const float width = rect().width - barWidth;
		_bar->arrange({ rect().x + width, rect().y, barWidth, rect().height });
		_bar->setRange(_content->desiredSize().y, rect().height);
		_content->arrange({ rect().x, rect().y - std::round(_bar->offset()), width, std::max(rect().height, _content->desiredSize().y) });
	}

	bool ScrollArea::onMouseWheel(float notches)
	{
		_bar->scrollTo(_bar->offset() - notches * kPixelsPerNotch);
		return true;
	}
}
