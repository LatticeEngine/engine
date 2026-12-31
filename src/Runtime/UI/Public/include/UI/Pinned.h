#pragma once

/// @file
/// Pinned: a widget that keeps others in a corner (ADR-0029, section 7).

#include <cstdint>

#include "Math/Vector.h"
#include "UI/Widget.h"

namespace lattice::ui {
	enum class Corner : std::uint8_t {
		TopLeft,
		TopRight,
		BottomLeft,
		BottomRight
	};

	/// Keeps its children in one corner of its place, each with the size it would like. Without it, a Panel in the root of an Interface
	/// covers the whole window.
	///
	/// The mouse goes through the part where no child is.
	class Pinned : public Widget {
	public:
		/// @param margin between the sides of its place and its children, in pixels.
		Pinned(Corner corner, float margin) noexcept : _corner(corner), _margin(margin) {}

		/// As Widget::widgetAt, but never itself: only a child, or null.
		[[nodiscard]] Widget* widgetAt(const math::Vec2& position) noexcept override;

	protected:
		math::Vec2 onMeasure() override;
		void onArrange() override;

	private:
		Corner _corner;
		float _margin;
	};
}
