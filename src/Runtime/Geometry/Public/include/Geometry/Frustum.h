#pragma once

/// @file
/// Frustum: the six planes of a camera's visible volume (ADR-0010).

#include <array>
#include <cstddef>
#include <ostream>

#include "Geometry/Plane.h"
#include "LatticeAssert.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"

namespace lattice::geometry {
	/// @cond
	using math::Mat4;
	using math::Vec3;
	using math::Vec4;
	/// @endcond

	/// The visible volume of a camera: six planes whose normals point inside (ADR-0010).
	/// A point is inside when its signed distance to every plane is >= 0.
	/// Built from a matrix only: there is no default constructor.
	class Frustum {
	public:
		/// Named indices for plane(). NEAR and FAR would clash with the Windows macros.
		static constexpr std::size_t LEFT = 0;
		static constexpr std::size_t RIGHT = 1;	///< index of the right plane
		static constexpr std::size_t BOTTOM = 2;	///< index of the bottom plane
		static constexpr std::size_t TOP = 3;	///< index of the top plane
		static constexpr std::size_t NEAR_PLANE = 4;	///< index of the near plane
		static constexpr std::size_t FAR_PLANE = 5;	///< index of the far plane

		/// Gribb and Hartmann, "Fast Extraction of Viewing Frustum Planes from the World-View-
		/// Projection Matrix" (2001). With clip = M * p and rows r0..r3 of M, a point is visible when
		///   -w <= x <= w,  -w <= y <= w,  0 <= z <= w
		/// Each inequality is a plane, e.g. x <= w gives (r3 - r0) . p >= 0. With reversed-Z
		/// (ADR-0019, section 4), depth is 1 on the near plane and 0 on the far plane: near is z <= w,
		/// so r3 - r2, and far is 0 <= z, so r2 alone.
		/// With a view-projection matrix, the planes come out in world space.
		[[nodiscard]] static Frustum fromMatrix(const Mat4& viewProjection) noexcept
		{
			const Vec4 r0 = viewProjection.row(0);
			const Vec4 r1 = viewProjection.row(1);
			const Vec4 r2 = viewProjection.row(2);
			const Vec4 r3 = viewProjection.row(3);

			return Frustum({
				planeFrom(r3 + r0),	// LEFT:   -w <= x
				planeFrom(r3 - r0),	// RIGHT:   x <= w
				planeFrom(r3 + r1),	// BOTTOM: -w <= y
				planeFrom(r3 - r1),	// TOP:     y <= w
				planeFrom(r3 - r2),	// NEAR:    z <= w
				planeFrom(r2),		// FAR:     0 <= z
			});
		}

		/// One of the six planes, by its named index (LEFT, RIGHT...).
		/// @pre `index < 6`.
		[[nodiscard]] const Plane& plane(std::size_t index) const noexcept
		{
			LATTICE_ASSERT(index < 6, Math, "Frustum plane index out of range");
			return _planes[index];
		}

	private:
		explicit Frustum(const std::array<Plane, 6>& planes) noexcept : _planes(planes) {}

		// (a, b, c, d) of ax + by + cz + d >= 0, scaled so that the normal has unit length:
		// the signed distances are then real distances.
		[[nodiscard]] static Plane planeFrom(const Vec4& v) noexcept
		{
			const float length = v.xyz().length();
			LATTICE_ASSERT(length > 0.0f, Math, "Degenerate frustum plane");
			return Plane(v.xyz() / length, v.w / length);
		}

		std::array<Plane, 6> _planes;
	};

	/// Also used by GoogleTest: Frustum(left: Plane(...), right: Plane(...), ..., far: Plane(...)).
	inline std::ostream& operator<<(std::ostream& os, const Frustum& f)
	{
		return os << "Frustum(left: " << f.plane(Frustum::LEFT)
			<< ", right: " << f.plane(Frustum::RIGHT)
			<< ", bottom: " << f.plane(Frustum::BOTTOM)
			<< ", top: " << f.plane(Frustum::TOP)
			<< ", near: " << f.plane(Frustum::NEAR_PLANE)
			<< ", far: " << f.plane(Frustum::FAR_PLANE) << ')';
	}
}
