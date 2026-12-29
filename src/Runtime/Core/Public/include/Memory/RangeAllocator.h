#pragma once

/// @file
/// RangeAllocator: shares a row of places between users that each take several in a row. Only numbers: it
/// knows nothing of what they stand for: meshes in a buffer (ADR-0024, section 2), or buffers in a block of video memory
/// (ADR-0027, section 8).

#include <cstdint>
#include <optional>
#include <vector>

namespace lattice::memory {
	/// Finds free places in [0, size). It never moves what is already placed.
	class RangeAllocator {
	public:
		/// All the places are free.
		explicit RangeAllocator(std::uint32_t size);

		/// The first of count free places in a row, which are then used: the first hole that is large enough.
		/// Nothing if there is none.
		/// @param alignment The first place is a multiple of it. The places skipped to reach it stay free.
		/// @pre count and alignment are above 0.
		[[nodiscard]] std::optional<std::uint32_t> allocate(std::uint32_t count, std::uint32_t alignment = 1);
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
