#include "UI/Rect.h"

#include <algorithm>

namespace lattice::ui {
	bool Rect::isEmpty() const noexcept
	{
		return !(width > 0.0f && height > 0.0f);	// not "<= 0": NaN would say no
	}

	bool Rect::contains(const math::Vec2& point) const noexcept
	{
		return point.x >= x && point.x < x + width && point.y >= y && point.y < y + height;
	}

	Rect intersection(const Rect& a, const Rect& b) noexcept
	{
		const float left = std::max(a.x, b.x);
		const float top = std::max(a.y, b.y);
		const float right = std::min(a.x + a.width, b.x + b.width);
		const float bottom = std::min(a.y + a.height, b.y + b.height);
		const Rect common{ left, top, right - left, bottom - top };		// negative if they do not meet
		return common.isEmpty() ? Rect{} : common;
	}
}
