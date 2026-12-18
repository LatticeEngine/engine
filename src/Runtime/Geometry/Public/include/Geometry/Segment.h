#pragma once

/// @file
/// Segment: the points between two ends (ADR-0010).

#include <ostream>

#include "Math/Vector.h"

namespace lattice::geometry {
	/// @cond
	using math::Vec3;
	/// @endcond

	/// The points between start and end (ADR-0010). start == end is allowed: a segment reduced
	/// to a point is a valid input for the distance and capsule queries.
	struct Segment {
		Vec3 start{};	///< one end
		Vec3 end{};	///< the other end

		constexpr Segment() noexcept = default;

		/// From its two ends.
		constexpr Segment(const Vec3& start_, const Vec3& end_) noexcept
			: start(start_), end(end_)
		{
		}

		/// From start to end, not normalised: its length is the length of the segment.
		[[nodiscard]] constexpr Vec3 direction() const noexcept
		{
			return end - start;
		}

		/// The length squared: no square root, so constexpr.
		[[nodiscard]] constexpr float squaredLength() const noexcept
		{
			return direction().squaredLength();
		}

		// Not constexpr: std::sqrt.
		/// Distance from start to end.
		[[nodiscard]] float length() const noexcept
		{
			return direction().length();
		}

		/// at(0) == start, at(1) == end.
		[[nodiscard]] constexpr Vec3 at(float t) const noexcept
		{
			return start + direction() * t;
		}
	};

	/// Also used by GoogleTest: Segment(start: Vec3(1, 2, 3), end: Vec3(4, 5, 6)).
	inline std::ostream& operator<<(std::ostream& os, const Segment& s)
	{
		return os << "Segment(start: " << s.start << ", end: " << s.end << ')';
	}
}
