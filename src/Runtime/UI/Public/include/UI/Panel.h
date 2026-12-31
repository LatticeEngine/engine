#pragma once

/// @file
/// Panel: a background behind other widgets (ADR-0029, section 7).

#include "Math/Vector.h"
#include "UI/Widget.h"

namespace lattice::ui {
	/// A rectangle of one colour, with its children over it, each in the whole place. Most often it has one, a Column or a Row.
	///
	/// It takes the buttons and the wheel of the mouse that its children leave: a click on it does not reach the scene behind.
	class Panel : public Widget {
	public:
		/// @param color as for DrawList::addRect.
		explicit Panel(const math::Vec4& color) noexcept : _color(color) {}

		void setColor(const math::Vec4& color) noexcept { _color = color; }
		[[nodiscard]] const math::Vec4& color() const noexcept { return _color; }

	protected:
		void onDraw(const Canvas& canvas) override;
		bool onMousePressed(platform::MouseButton button, const math::Vec2& position) override;
		bool onMouseWheel(float notches) override;

	private:
		math::Vec4 _color;
	};
}
