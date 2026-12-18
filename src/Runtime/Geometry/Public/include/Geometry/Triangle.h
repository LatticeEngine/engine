#pragma once

/// @file
/// Triangle: three vertices with a winding (ADR-0010).

#include <ostream>

#include "Geometry/Plane.h"
#include "LatticeAssert.h"
#include "Math/Vector.h"

namespace lattice::geometry {
	/// @cond
	using math::Vec3;
	/// @endcond

	/// A triangle, possibly degenerate (aligned vertices): that is allowed, but it has no normal.
	/// Winding (ADR-0010, section 3): normal() = (b - a) x (c - a), normalised. In our left-handed
	/// system it points toward a viewer who sees a, b, c clockwise: Direct3D's default front face.
	struct Triangle {
		Vec3 a{};	///< first vertex
		Vec3 b{};	///< second vertex
		Vec3 c{};	///< third vertex

		constexpr Triangle() noexcept = default;

		/// From its three vertices, in winding order.
		constexpr Triangle(const Vec3& a_, const Vec3& b_, const Vec3& c_) noexcept
			: a(a_), b(b_), c(c_)
		{
		}

		/// Not normalised: its length is twice the area. Enough to know which way the triangle
		/// faces, with no square root.
		[[nodiscard]] constexpr Vec3 unnormalisedNormal() const noexcept
		{
			return (b - a).crossProduct(c - a);
		}

		/// Unit normal, (b - a) x (c - a) normalised (see the winding above).
		/// @pre The triangle is not degenerate: aligned vertices have no normal.
		[[nodiscard]] Vec3 normal() const noexcept
		{
			const Vec3 n = unnormalisedNormal();
			LATTICE_ASSERT(n.squaredLength() > 0.0f, Math, "A degenerate triangle has no normal");
			return n.normalisedCopy();
		}

		/// Half the parallelogram spanned by the two edges. 0 for a degenerate triangle.
		[[nodiscard]] float area() const noexcept
		{
			return unnormalisedNormal().length() * 0.5f;
		}

		/// The average of the vertices: the triangle's center of mass.
		[[nodiscard]] constexpr Vec3 centroid() const noexcept
		{
			return (a + b + c) / 3.0f;
		}

		/// Same normal and same winding as Plane::fromPoints(a, b, c).
		[[nodiscard]] Plane plane() const noexcept
		{
			return Plane::fromPointNormal(a, normal());
		}
	};

	/// Also used by GoogleTest: Triangle(a: Vec3(1, 2, 3), b: Vec3(4, 5, 6), c: Vec3(7, 8, 9)).
	inline std::ostream& operator<<(std::ostream& os, const Triangle& t)
	{
		return os << "Triangle(a: " << t.a << ", b: " << t.b << ", c: " << t.c << ')';
	}
}
