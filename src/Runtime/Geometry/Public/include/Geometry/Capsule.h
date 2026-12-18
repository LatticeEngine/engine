#pragma once

/// @file
/// Capsule: a segment with a radius (ADR-0010).

#include <ostream>

#include "Geometry/AABB.h"
#include "Geometry/Segment.h"
#include "LatticeAssert.h"
#include "Math/Vector.h"

namespace lattice::geometry {
	/// @cond
	using math::Vec3;
	/// @endcond

	/// A segment swollen by a radius: a cylinder with a half-sphere at each end (ADR-0010).
	/// Closed: the surface is inside. start == end is allowed, and gives a sphere.
	struct Capsule {
		Vec3 start{};	///< center of one end sphere
		Vec3 end{};	///< center of the other end sphere
		float radius = 0.0f;	///< distance from the axis to the surface

		constexpr Capsule() noexcept = default;

		/// @pre `radius >= 0`.
		constexpr Capsule(const Vec3& start_, const Vec3& end_, float radius_) noexcept
			: start(start_), end(end_), radius(radius_)
		{
			LATTICE_ASSERT(radius >= 0.0f, Math, "Capsule radius must not be negative");
		}

		/// The axis of the capsule.
		[[nodiscard]] constexpr Segment segment() const noexcept
		{
			return Segment(start, end);
		}

		/// Inside when the distance to the axis segment is at most the radius.
		/// Squared distances only: no square root, so constexpr.
		[[nodiscard]] constexpr bool contains(const Vec3& p) const noexcept
		{
			return (p - closestPointOnAxis(p)).squaredLength() <= radius * radius;
		}

		/// The box of the two end spheres.
		[[nodiscard]] constexpr AABB toAABB() const noexcept
		{
			const AABB ends = AABB().merged(start).merged(end);
			const Vec3 r(radius);
			return AABB(ends.min - r, ends.max + r);
		}

	private:
		// p projected on the line of the axis, then clamped to the segment: past an end, the
		// closest point is that end, which is what makes the caps round.
		[[nodiscard]] constexpr Vec3 closestPointOnAxis(const Vec3& p) const noexcept
		{
			const Vec3 axis = end - start;
			const float squaredLength = axis.squaredLength();
			if (squaredLength == 0.0f)
				return start;	// degenerate capsule: a sphere around start

			float t = (p - start).dotProduct(axis) / squaredLength;
			t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
			return start + axis * t;
		}
	};

	/// Also used by GoogleTest: Capsule(start: Vec3(0, 0, 0), end: Vec3(0, 4, 0), radius: 1).
	inline std::ostream& operator<<(std::ostream& os, const Capsule& c)
	{
		return os << "Capsule(start: " << c.start << ", end: " << c.end << ", radius: " << c.radius << ')';
	}
}
