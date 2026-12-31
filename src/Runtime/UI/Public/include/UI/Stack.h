#pragma once

/// @file
/// Column and Row: widgets that put their children one after the other (ADR-0029, section 7).

#include <cstdint>

#include "Math/Vector.h"
#include "UI/Widget.h"

namespace lattice::ui {
	/// Where the next child of a Stack goes.
	enum class Direction : std::uint8_t {
		Right,	///< a row
		Down	///< a column
	};

	/// The empty pixels of a Stack.
	struct StackSpace {
		float padding{ 0.0f };	///< between its sides and its children, on the four sides
		float between{ 0.0f };	///< between two children: none before the first one nor after the last one
	};

	/// Puts its children one after the other: what Column and Row share.
	///
	/// Along its direction, each child has the size it would like. Across it, each has all the room inside the padding: the buttons of
	/// a column all have the same width.
	///
	/// The children that are Widget::isFilling() share the room that is left along the direction.
	///
	/// If the place is too small, the last children go out of it: they are not made smaller.
	class Stack : public Widget {
	public:
		Stack(Direction direction, const StackSpace& space) noexcept : _direction(direction), _space(space) {}

	protected:
		math::Vec2 onMeasure() override;
		void onArrange() override;

	private:
		Direction _direction;
		StackSpace _space;
	};

	/// Its children from top to bottom.
	class Column : public Stack {
	public:
		explicit Column(const StackSpace& space = {}) noexcept : Stack(Direction::Down, space) {}
	};

	/// Its children from left to right.
	class Row : public Stack {
	public:
		explicit Row(const StackSpace& space = {}) noexcept : Stack(Direction::Right, space) {}
	};
}
