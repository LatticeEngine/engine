#pragma once

/// @file
/// Quad: a rectangle in 3D (ADR-0010).

#include <array>
#include <ostream>

#include "Geometry/Plane.h"
#include "LatticeAssert.h"
#include "Math/Vector.h"

namespace lattice::geometry {
	/// @cond
	using math::Vec3;
	/// @endcond

	/// A rectangle in 3D: the points center + s * halfU + t * halfV, s and t in [-1, 1] (ADR-0010).
	/// halfU and halfV are orthogonal, so the shape is always a flat rectangle.
	/// Its corners are clockwise seen from the front, like Triangle, so normal() = halfU x halfV.
	struct Quad {
		Vec3 center{};	///< center of the rectangle
		Vec3 halfU{};	///< from the center to the middle of one side
		Vec3 halfV{};	///< from the center to the middle of the next side, orthogonal to halfU

		constexpr Quad() noexcept = default;

		/// @pre `halfU` and `halfV` are orthogonal.
		constexpr Quad(const Vec3& center_, const Vec3& halfU_, const Vec3& halfV_) noexcept
			: center(center_), halfU(halfU_), halfV(halfV_)
		{
			// Orthogonal: |U . V| <= 1e-3 |U| |V|, compared squared to avoid two square roots.
			const float dot = halfU.dotProduct(halfV);
			LATTICE_ASSERT(dot * dot <= 1e-6f * halfU.squaredLength() * halfV.squaredLength(), Math,
				"Quad half axes must be orthogonal");
		}

		/// center - U - V, center + U - V, center + U + V, center - U + V: clockwise seen from the
		/// front, so both triangles (0, 1, 2) and (0, 2, 3) face the same way as the quad.
		[[nodiscard]] constexpr std::array<Vec3, 4> corners() const noexcept
		{
			return {
				center - halfU - halfV,
				center + halfU - halfV,
				center + halfU + halfV,
				center - halfU + halfV,
			};
		}

		/// Unit normal, halfU x halfV normalised: the side seen as front.
		/// @pre The quad is not degenerate (no zero half axis).
		[[nodiscard]] Vec3 normal() const noexcept
		{
			const Vec3 n = halfU.crossProduct(halfV);
			LATTICE_ASSERT(n.squaredLength() > 0.0f, Math, "A degenerate quad has no normal");
			return n.normalisedCopy();
		}

		/// Full width times full height: 2 |U| x 2 |V|. With orthogonal axes, |U x V| = |U| |V|:
		/// one square root instead of two.
		[[nodiscard]] float area() const noexcept
		{
			return 4.0f * halfU.crossProduct(halfV).length();
		}

		/// The plane of the quad, facing like normal().
		/// @pre The quad is not degenerate.
		[[nodiscard]] Plane plane() const noexcept
		{
			return Plane::fromPointNormal(center, normal());
		}
	};

	/// Also used by GoogleTest: Quad(center: Vec3(1, 2, 3), halfU: Vec3(2, 0, 0), halfV: Vec3(0, 1, 0)).
	inline std::ostream& operator<<(std::ostream& os, const Quad& q)
	{
		return os << "Quad(center: " << q.center << ", halfU: " << q.halfU << ", halfV: " << q.halfV << ')';
	}
}
