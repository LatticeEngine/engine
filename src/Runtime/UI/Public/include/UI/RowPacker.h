#pragma once

/// @file
/// RowPacker: finds a place for small images in a large one (ADR-0029, section 7).

#include <cstdint>
#include <optional>

namespace lattice::ui {
	/// The top left corner of an image in the large one, in pixels.
	struct PackedPlace {
		std::uint32_t x{ 0 };
		std::uint32_t y{ 0 };
	};

	/// Puts images side by side in rows, as words on a page: when one no longer fits on the right, a new row starts below the tallest
	/// of the row. Good for letters, whose heights are close. Nothing is ever taken out.
	///
	/// It only counts: it knows neither the images nor their pixels.
	class RowPacker {
	public:
		/// Pixels left empty between two images, so that none shows on the side of another one.
		static constexpr std::uint32_t kGap = 1;

		/// @param width, height of the large image, in pixels.
		RowPacker(std::uint32_t width, std::uint32_t height) noexcept;

		/// A place for an image of this size, that no other one has.
		/// @return Nothing if there is no room. A smaller image may still fit after that.
		/// @pre width and height are above 0.
		[[nodiscard]] std::optional<PackedPlace> add(std::uint32_t width, std::uint32_t height) noexcept;

	private:
		std::uint32_t _width;
		std::uint32_t _height;
		std::uint32_t _x{ 0 };			// where the next image of the row goes
		std::uint32_t _y{ 0 };			// the top of the row
		std::uint32_t _rowHeight{ 0 };	// the tallest image of the row
	};
}
