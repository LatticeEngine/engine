#pragma once

/// @file
/// RangeAllocator: shares a row of places between users that each take several in a row. Only numbers: it
/// knows nothing of what they stand for (ADR-0024, section 2).

#include <cstdint>
#include <optional>
#include <vector>

namespace lattice::renderer {
	/// Finds free places in [0, size). It never moves what is already placed.
	class RangeAllocator {
	public:
		/// All the places are free.
		explicit RangeAllocator(std::uint32_t size);

		/// The first of count free places in a row, which are then used: the first hole that is large enough.
		/// Nothing if there is none.
		/// @pre count is above 0.
		[[nodiscard]] std::optional<std::uint32_t> allocate(std::uint32_t count);
		/// Gives back count places from offset, exactly as one allocate() gave them.
		void release(std::uint32_t offset, std::uint32_t count);

		/// How many places are free in all. They may not be in a row.
		[[nodiscard]] std::uint32_t freeCount() const noexcept { return _freeCount; }

	private:
		struct Range {
			std::uint32_t offset;
			std::uint32_t count;
		};
		std::vector<Range> _free;	// in order; two of them never touch, they would be one
		std::uint32_t _freeCount;
	};
}
