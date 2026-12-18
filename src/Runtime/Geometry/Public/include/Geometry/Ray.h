#pragma once

/// @file
/// Ray: a half-line for raycasts (ADR-0010).

#include <ostream>

#include "LatticeAssert.h"
#include "Math/MathsGeneral.h"
#include "Math/Vector.h"

namespace lattice::geometry {
	/// @cond
	using math::Vec3;
	/// @endcond

	/// Half-line origin + t * direction, t >= 0 (ADR-0010).
	/// direction has unit length, so t is a distance.
	struct Ray {
		Vec3 origin{};	///< where the ray starts
		Vec3 direction{ 0.0f, 0.0f, 1.0f };	///< unit length; +Z by default

		constexpr Ray() noexcept = default;

		/// @pre `direction` is unit length.
		constexpr Ray(const Vec3& origin_, const Vec3& direction_) noexcept
			: origin(origin_), direction(direction_)
		{
			LATTICE_ASSERT(math::nearlyEqual(direction.squaredLength(), 1.0f, 1e-3f), Math, "Ray direction must be unit length");
		}

		/// The point at distance t from the origin.
		[[nodiscard]] constexpr Vec3 at(float t) const noexcept
		{
			return origin + direction * t;
		}
	};

	/// Also used by GoogleTest: Ray(origin: Vec3(1, 2, 3), direction: Vec3(0, 0, 1)).
	// inline: a non-template function defined in a header.
	inline std::ostream& operator<<(std::ostream& os, const Ray& r)
	{
		return os << "Ray(origin: " << r.origin << ", direction: " << r.direction << ')';
	}
}
