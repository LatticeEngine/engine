#pragma once

/// @file
/// OBB: oriented bounding box (ADR-0010).

#include <array>
#include <cmath>
#include <cstddef>
#include <ostream>

#include "Geometry/AABB.h"
#include "LatticeAssert.h"
#include "Math/Matrix.h"
#include "Math/MathsGeneral.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"

namespace lattice::geometry {
	/// @cond
	using math::Mat3;
	using math::Mat4;
	using math::Quat;
	using math::Vec3;
	/// @endcond

	/// Oriented box (ADR-0010): center, halfExtents along its own axes, and the orientation of
	/// those axes as a unit quaternion (16 bytes, and it cannot drift away from a rotation the
	/// way a matrix can). Closed: the faces are inside.
	struct OBB {
		Vec3 center{};	///< center of the box
		Vec3 halfExtents{};	///< half the size along each of its own axes
		Quat orientation{};	///< identity

		constexpr OBB() noexcept = default;

		/// @pre `halfExtents >= 0` on every axis, and `orientation` is a unit quaternion.
		constexpr OBB(const Vec3& center_, const Vec3& halfExtents_, const Quat& orientation_) noexcept
			: center(center_), halfExtents(halfExtents_), orientation(orientation_)
		{
			LATTICE_ASSERT(halfExtents.x >= 0.0f && halfExtents.y >= 0.0f && halfExtents.z >= 0.0f, Math,
				"OBB half extents must not be negative");
			LATTICE_ASSERT(math::nearlyEqual(orientation.squaredLength(), 1.0f, 1e-3f), Math,
				"OBB orientation must be a unit quaternion");
		}

		/// The box of transform * box: the translation goes to center, the rotation to orientation,
		/// and the scale of each axis (the length of each column) multiplies halfExtents.
		/// @pre The matrix is translation * rotation * scale, with positive scales and no shear.
		[[nodiscard]] static OBB fromAABB(const AABB& box, const Mat4& transform) noexcept
		{
			const Vec3 c0 = transform[0].xyz();
			const Vec3 c1 = transform[1].xyz();
			const Vec3 c2 = transform[2].xyz();
			const Vec3 scale(c0.length(), c1.length(), c2.length());
			LATTICE_ASSERT(scale.x > 0.0f && scale.y > 0.0f && scale.z > 0.0f, Math, "Cannot build an OBB from a matrix with a zero scale");

			const Mat3 rotation = Mat3::fromColumns(c0 / scale.x, c1 / scale.y, c2 / scale.z);
			return OBB(transform.transformPoint(box.center()), box.halfExtents() * scale,
				Quat::fromRotationMatrix(rotation));
		}

		/// The box's own X, Y and Z axes in world space, unit length.
		[[nodiscard]] std::array<Vec3, 3> axes() const noexcept
		{
			return { orientation * Vec3(1, 0, 0), orientation * Vec3(0, 1, 0), orientation * Vec3(0, 0, 1) };
		}

		/// Same convention as AABB::corners(): bit i of the index picks the sign along axis i.
		[[nodiscard]] std::array<Vec3, 8> corners() const noexcept
		{
			const std::array<Vec3, 3> a = axes();
			const Vec3 ex = a[0] * halfExtents.x;
			const Vec3 ey = a[1] * halfExtents.y;
			const Vec3 ez = a[2] * halfExtents.z;

			std::array<Vec3, 8> result{};
			for (std::size_t i = 0; i < 8; ++i)
				result[i] = center + ((i & 1) ? ex : -ex) + ((i & 2) ? ey : -ey) + ((i & 4) ? ez : -ez);
			return result;
		}

		/// The point, seen in the box's own axes, must be within halfExtents on each of them.
		[[nodiscard]] bool contains(const Vec3& p) const noexcept
		{
			const Vec3 d = p - center;
			const std::array<Vec3, 3> a = axes();
			for (std::size_t i = 0; i < 3; ++i)
				if (std::abs(d.dotProduct(a[i])) > halfExtents[i])
					return false;
			return true;
		}

		/// The smallest axis-aligned box around it. On world axis j, the box reaches as far as the
		/// sum of what each of its own axes contributes along j: |axis_i[j]| * halfExtents[i].
		[[nodiscard]] AABB toAABB() const noexcept
		{
			const std::array<Vec3, 3> a = axes();
			Vec3 half;
			for (std::size_t j = 0; j < 3; ++j)
				half[j] = std::abs(a[0][j]) * halfExtents.x + std::abs(a[1][j]) * halfExtents.y + std::abs(a[2][j]) * halfExtents.z;
			return AABB::fromCenterHalfExtents(center, half);
		}
	};

	/// Also used by GoogleTest:
	/// OBB(center: Vec3(1, 2, 3), halfExtents: Vec3(4, 5, 6), orientation: Quat(0, 0, 0, 1)).
	inline std::ostream& operator<<(std::ostream& os, const OBB& b)
	{
		return os << "OBB(center: " << b.center << ", halfExtents: " << b.halfExtents
			<< ", orientation: " << b.orientation << ')';
	}
}
