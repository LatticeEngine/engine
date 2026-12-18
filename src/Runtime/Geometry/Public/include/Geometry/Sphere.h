#pragma once

/// @file
/// Sphere: a ball, also used as a bounding sphere (ADR-0010).

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <ostream>
#include <span>

#include "LatticeAssert.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"

namespace lattice::geometry {
	/// @cond
	using math::Mat4;
	using math::Vec3;
	/// @endcond

	/// A ball, closed: the surface is inside (ADR-0010). Also the bounding sphere.
	struct Sphere {
		Vec3 center{};	///< center of the ball
		float radius = 0.0f;	///< never negative; 0 is a point

		constexpr Sphere() noexcept = default;

		/// @pre `radius >= 0`.
		constexpr Sphere(const Vec3& center_, float radius_) noexcept
			: center(center_), radius(radius_)
		{
			LATTICE_ASSERT(radius >= 0.0f, Math, "Sphere radius must not be negative");
		}

		/// Squared distances: no square root, so constexpr.
		[[nodiscard]] constexpr bool contains(const Vec3& p) const noexcept
		{
			return (p - center).squaredLength() <= radius * radius;
		}

		/// The smallest sphere containing both.
		[[nodiscard]] Sphere merged(const Sphere& other) const noexcept
		{
			const Vec3 toOther = other.center - center;
			const float squaredDistance = toOther.squaredLength();

			// One sphere inside the other (concentric spheres included): the larger one wins.
			// Tested before any division, since toOther may be zero.
			const float radiusDiff = other.radius - radius;
			if (radiusDiff * radiusDiff >= squaredDistance)
				return radius >= other.radius ? *this : other;

			// The new sphere spans from the far side of this one to the far side of the other,
			// along the line between the centers.
			const float distance = std::sqrt(squaredDistance);
			const float newRadius = (distance + radius + other.radius) * 0.5f;
			return Sphere(center + toOther * ((newRadius - radius) / distance), newRadius);
		}

		/// The center follows the matrix; the radius is scaled by the largest scale of the matrix
		/// (the longest column of its 3x3 part), so the result still contains the transformed
		/// object, even with a non-uniform scale.
		[[nodiscard]] Sphere transformed(const Mat4& m) const noexcept
		{
			const float maxSquaredScale = std::max({ m[0].xyz().squaredLength(),
				m[1].xyz().squaredLength(), m[2].xyz().squaredLength() });
			return Sphere(m.transformPoint(center), radius * std::sqrt(maxSquaredScale));
		}

		/// Ritter's bounding sphere: two passes over the points, at most a few percent larger
		/// than the optimal sphere.
		/// @pre `points` is not empty.
		[[nodiscard]] static Sphere fromPoints(std::span<const Vec3> points) noexcept
		{
			LATTICE_ASSERT(!points.empty(), Math, "Cannot build a sphere from no points");

			// 1. A rough diameter: the point farthest from the first one, then the point
			//    farthest from that one.
			const Vec3 y = farthestFrom(points[0], points);
			const Vec3 z = farthestFrom(y, points);
			Sphere s((y + z) * 0.5f, (z - y).length() * 0.5f);

			// 2. Grow the sphere just enough for every point left outside.
			for (const Vec3& p : points) {
				const float squaredDistance = (p - s.center).squaredLength();
				if (squaredDistance > s.radius * s.radius) {
					const float distance = std::sqrt(squaredDistance);
					const float newRadius = (s.radius + distance) * 0.5f;
					s.center = s.center + (p - s.center) * ((newRadius - s.radius) / distance);
					s.radius = newRadius;
				}
			}
			return s;
		}

	private:
		[[nodiscard]] static Vec3 farthestFrom(const Vec3& from, std::span<const Vec3> points) noexcept
		{
			Vec3 farthest = from;
			float best = 0.0f;
			for (const Vec3& p : points) {
				const float squaredDistance = (p - from).squaredLength();
				if (squaredDistance > best) {
					best = squaredDistance;
					farthest = p;
				}
			}
			return farthest;
		}
	};

	/// Also used by GoogleTest: Sphere(center: Vec3(1, 2, 3), radius: 4).
	inline std::ostream& operator<<(std::ostream& os, const Sphere& s)
	{
		return os << "Sphere(center: " << s.center << ", radius: " << s.radius << ')';
	}
}
