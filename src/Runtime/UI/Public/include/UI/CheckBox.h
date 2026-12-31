#pragma once

/// @file
/// CheckBox: a yes or a no (ADR-0029, section 7).

#include <functional>
#include <utility>

#include "Math/Color.h"
#include "Math/Vector.h"
#include "UI/Widget.h"

namespace lattice::ui {
	/// How a CheckBox looks. The colours are as for DrawList::addRect.
	struct CheckBoxStyle {
		math::Vec4 color{ math::srgbToLinear(math::Vec4(0.07f, 0.08f, 0.10f, 1.0f)) };
		math::Vec4 hovered{ math::srgbToLinear(math::Vec4(0.20f, 0.23f, 0.28f, 1.0f)) };
		math::Vec4 on{ math::srgbToLinear(math::Vec4(0.30f, 0.55f, 0.95f, 1.0f)) };	///< the square inside, when it is on
		float size{ 16.0f };	///< of its side, in pixels
	};

	/// A square that is full or empty. A click changes it.
	///
	/// In a larger place, it is on the left and in the middle of the height; only the square can be clicked.
	class CheckBox : public Widget {
	public:
		/// @param onChange called with the new value at each click, while the events are read. Can be empty.
		CheckBox(bool on, std::function<void(bool)> onChange, const CheckBoxStyle& style = {}) : _onChange(std::move(onChange)), _style(style), _on(on) {}

		[[nodiscard]] bool isOn() const noexcept { return _on; }
		/// Changes it, without calling onChange.
		void setOn(bool on) noexcept { _on = on; }

	protected:
		math::Vec2 onMeasure() override { return { _style.size, _style.size }; }
		void onDraw(const Canvas& canvas) override;
		bool onMousePressed(platform::MouseButton button, const math::Vec2& position) override;
		void onMouseReleased(platform::MouseButton button, const math::Vec2& position) override;

	private:
		[[nodiscard]] Rect square() const noexcept;

		std::function<void(bool)> _onChange;
		CheckBoxStyle _style;
		bool _on;
	};
}
