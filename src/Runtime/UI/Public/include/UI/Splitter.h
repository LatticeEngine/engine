#pragma once

/// @file
/// Splitter: two widgets and a border to drag between them (ADR-0029, section 7).

#include <cstdint>

#include "Math/Color.h"
#include "Math/Vector.h"
#include "UI/Stack.h"
#include "UI/Widget.h"

namespace lattice::ui {
	/// One of the two children of a Splitter.
	enum class Side : std::uint8_t {
		First,	///< on the left, or above
		Second	///< on the right, or below
	};

	/// How a Splitter looks. The colours are as for DrawList::addRect.
	struct SplitterStyle {
		math::Vec4 color{ math::srgbToLinear(math::Vec4(0.05f, 0.06f, 0.07f, 1.0f)) };
		math::Vec4 active{ math::srgbToLinear(math::Vec4(0.30f, 0.55f, 0.95f, 1.0f)) };	///< the mouse is over the border, or drags it
		float border{ 5.0f };	///< in whole pixels: enough to be caught by the mouse
	};

	/// Shares its place between two children, with a border that the user drags.
	///
	/// One of the two keeps its size when the window changes, the other one takes the rest: a list of files stays as wide, and the scene
	/// beside it grows.
	///
	/// ```cpp
	/// auto& splitter = root.addChild<Splitter>(Direction::Right, Side::First, 240.0f);
	/// splitter.addChild<Panel>(grey);		// 240 pixels wide
	/// splitter.addChild<Viewport>();		// the rest
	/// ```
	class Splitter : public Widget {
	public:
		/// The smallest size that the border can give to a child, in pixels.
		static constexpr float kSmallest = 48.0f;

		/// @param direction where the second child is, from the first one.
		/// @param sized the child that keeps its size.
		/// @param size of this child along the direction, in pixels.
		Splitter(Direction direction, Side sized, float size, const SplitterStyle& style = {}) noexcept
			: _direction(direction), _sized(sized), _size(size), _style(style) {}

		/// The size that the child is meant to have. In a place that is too small, it has less, until the place grows again.
		[[nodiscard]] float size() const noexcept { return _size; }
		void setSize(float size) noexcept { _size = size; }

	protected:
		/// @pre It has two children.
		math::Vec2 onMeasure() override;
		void onArrange() override;
		void onDraw(const Canvas& canvas) override;
		bool onMousePressed(platform::MouseButton button, const math::Vec2& position) override;
		void onMouseDragged(const math::Vec2& position) override;
		[[nodiscard]] platform::Cursor cursor() const noexcept override;

	private:
		// Of a point or of the place, along the direction.
		[[nodiscard]] float along(float x, float y) const noexcept { return _direction == Direction::Right ? x : y; }
		// The size that the child has here, in whole pixels: _size, if there is room.
		[[nodiscard]] float fittedSize() const noexcept;
		// From the start of this widget to the border.
		[[nodiscard]] float borderStart() const noexcept;

		Direction _direction;
		Side _sized;
		float _size;
		SplitterStyle _style;
		float _grab{ 0.0f };	// from the start of the border to the mouse, while it is dragged
	};
}
