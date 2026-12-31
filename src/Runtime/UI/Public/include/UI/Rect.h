#pragma once

/// @file
/// Rect: a place on the screen (ADR-0029, section 7).

#include "Math/Vector.h"

namespace lattice::ui {
	/// A rectangle in pixels, from the top left corner of the window: x goes right, y goes down.
	struct Rect {
		float x{ 0.0f };		///< the left side
		float y{ 0.0f };		///< the top
		float width{ 0.0f };
		float height{ 0.0f };

		bool operator==(const Rect&) const = default;

		/// Whether it holds no pixel: a size of 0, negative, or not a number.
		[[nodiscard]] bool isEmpty() const noexcept;
		/// Whether a point is inside. The left side and the top are, the right side and the bottom are not: two buttons that touch never
		/// both have the mouse.
		[[nodiscard]] bool contains(const math::Vec2& point) const noexcept;
	};

	/// The part that is in both: an empty Rect{} if they do not meet. Two that only share a side do not.
	[[nodiscard]] Rect intersection(const Rect& a, const Rect& b) noexcept;
}
