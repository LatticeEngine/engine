#pragma once

/// @file
/// Plane: an infinite plane, normal and distance (ADR-0010).

#include <ostream>

#include "LatticeAssert.h"
#include "Math/MathsGeneral.h"
#include "Math/Vector.h"

namespace lattice::geometry {
	/// @cond
	using math::Vec3;
	/// @endcond

	/// Points p with dot(normal, p) + d == 0, normal unit length (ADR-0010).
	/// signedDistance(p) is positive on the side the normal points to (the front).
	/// (normal, d) is the Vec4 (a, b, c, d) of the equation ax + by + cz + d = 0.
	struct Plane {
		Vec3 normal{ 0.0f, 1.0f, 0.0f };	///< the ground by default
		float d = 0.0f;	///< signed distance from the origin to the plane

		constexpr Plane() noexcept = default;

		/// @pre `normal` is unit length.
		constexpr Plane(const Vec3& normal_, float d_) noexcept
			: normal(normal_), d(d_)
		{
			LATTICE_ASSERT(math::nearlyEqual(normal.squaredLength(), 1.0f, 1e-3f), Math, "Plane normal must be unit length");
		}

		/// The point is on the plane: dot(normal, point) + d == 0, so d = -dot(normal, point).
		[[nodiscard]] static constexpr Plane fromPointNormal(const Vec3& point, const Vec3& normal) noexcept
		{
			return Plane(normal, -normal.dotProduct(point));
		}

		/// Same winding as Triangle (ADR-0010, section 3): the normal is (b - a) x (c - a),
		/// pointing toward a viewer who sees a, b, c clockwise.
		/// @pre The points are not aligned.
		// Not constexpr: normalising needs std::sqrt.
		[[nodiscard]] static Plane fromPoints(const Vec3& a, const Vec3& b, const Vec3& c) noexcept
		{
			const Vec3 n = (b - a).crossProduct(c - a);
			LATTICE_ASSERT(n.squaredLength() > 0.0f, Math, "Cannot build a plane from aligned points");
			return fromPointNormal(a, n.normalisedCopy());
		}

		/// Distance from p to the plane: positive in front, negative behind.
		[[nodiscard]] constexpr float signedDistance(const Vec3& p) const noexcept
		{
			return normal.dotProduct(p) + d;
		}

		/// The closest point on the plane: p moved back along the normal by its distance.
		[[nodiscard]] constexpr Vec3 project(const Vec3& p) const noexcept
		{
			return p - normal * signedDistance(p);
		}

		/// Same points, front and back swapped: dot(-normal, p) - d == 0 is the same equation.
		[[nodiscard]] constexpr Plane flipped() const noexcept
		{
			return Plane(-normal, -d);
		}
	};

	/// Also used by GoogleTest: Plane(normal: Vec3(0, 1, 0), d: -2).
	inline std::ostream& operator<<(std::ostream& os, const Plane& p)
	{
		return os << "Plane(normal: " << p.normal << ", d: " << p.d << ')';
	}
}
