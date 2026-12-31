#pragma once

/// @file
/// Rect: a place on the screen (ADR-0029, section 7).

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
	};

	/// The part that is in both: an empty Rect{} if they do not meet. Two that only share a side do not.
	[[nodiscard]] Rect intersection(const Rect& a, const Rect& b) noexcept;
}
