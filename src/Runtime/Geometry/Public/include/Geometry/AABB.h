#pragma once

/// @file
/// AABB: axis-aligned bounding box (ADR-0010).

#include <array>
#include <cfloat>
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

	/// Axis-aligned box, closed: the faces are inside (ADR-0010).
	/// Stored as min and max, the best layout for merging.
	///
	/// The default value is EMPTY: min = +FLT_MAX, max = -FLT_MAX. It is the neutral element of
	/// merge, as the identity is for the matrix product: AABB box; for (p : points) box.merge(p);
	/// needs no special case. FLT_MAX rather than infinity keeps the arithmetic finite.
	struct AABB {
		Vec3 min{ FLT_MAX, FLT_MAX, FLT_MAX };	///< smallest x, y and z
		Vec3 max{ -FLT_MAX, -FLT_MAX, -FLT_MAX };	///< largest x, y and z

		static const AABB EMPTY;	///< contains nothing: the starting value for merge()

		/// EMPTY. Does not go through the assert below: it is the only box allowed to break min <= max.
		constexpr AABB() noexcept = default;

		/// min == max on some axes is allowed: a flat box, or a single point.
		/// @pre `min <= max` on every axis.
		constexpr AABB(const Vec3& min_, const Vec3& max_) noexcept
			: min(min_), max(max_)
		{
			LATTICE_ASSERT(min.x <= max.x && min.y <= max.y && min.z <= max.z, Math, "AABB min must not be greater than max");
		}

		/// The box center +/- halfExtents.
		/// @pre `halfExtents >= 0` on every axis.
		[[nodiscard]] static constexpr AABB fromCenterHalfExtents(const Vec3& center, const Vec3& halfExtents) noexcept
		{
			return AABB(center - halfExtents, center + halfExtents);
		}

		/// No points gives EMPTY.
		[[nodiscard]] static constexpr AABB fromPoints(std::span<const Vec3> points) noexcept
		{
			AABB box;
			for (const Vec3& p : points)
				box.merge(p);
			return box;
		}

		/// @name Measures
		/// @{

		/// True for EMPTY, or any box with min > max on an axis.
		[[nodiscard]] constexpr bool isEmpty() const noexcept
		{
			return min.x > max.x || min.y > max.y || min.z > max.z;
		}

		/// The middle of the box.
		[[nodiscard]] constexpr Vec3 center() const noexcept { return (min + max) * 0.5f; }
		/// The size along each axis: max - min.
		[[nodiscard]] constexpr Vec3 extents() const noexcept { return max - min; }
		/// Half the size along each axis.
		[[nodiscard]] constexpr Vec3 halfExtents() const noexcept { return extents() * 0.5f; }

		/// Used by the surface area heuristic when building a BVH.
		[[nodiscard]] constexpr float surfaceArea() const noexcept
		{
			const Vec3 e = extents();
			return 2.0f * (e.x * e.y + e.y * e.z + e.z * e.x);
		}

		/// Width * height * depth.
		[[nodiscard]] constexpr float volume() const noexcept
		{
			const Vec3 e = extents();
			return e.x * e.y * e.z;
		}

		/// The eight combinations of min and max; bit 0 picks x, bit 1 y, bit 2 z.
		[[nodiscard]] constexpr std::array<Vec3, 8> corners() const noexcept
		{
			std::array<Vec3, 8> result{};
			for (std::size_t i = 0; i < 8; ++i)
				result[i] = Vec3((i & 1) ? max.x : min.x, (i & 2) ? max.y : min.y, (i & 4) ? max.z : min.z);
			return result;
		}

		/// @}

		/// @name contains
		/// @{

		/// Always false for EMPTY, since min > max there.
		[[nodiscard]] constexpr bool contains(const Vec3& p) const noexcept
		{
			return min.x <= p.x && p.x <= max.x
				&& min.y <= p.y && p.y <= max.y
				&& min.z <= p.z && p.z <= max.z;
		}

		/// True when box is entirely inside, faces included.
		[[nodiscard]] constexpr bool contains(const AABB& box) const noexcept
		{
			return min.x <= box.min.x && box.max.x <= max.x
				&& min.y <= box.min.y && box.max.y <= max.y
				&& min.z <= box.min.z && box.max.z <= max.z;
		}

		/// @}

		/// @name merge
		/// @{

		/// In place; returns *this, like the compound assignments.
		constexpr AABB& merge(const Vec3& p) noexcept
		{
			min = componentMin(min, p);
			max = componentMax(max, p);
			return *this;
		}

		/// Merging EMPTY changes nothing: its min is +FLT_MAX and its max -FLT_MAX.
		constexpr AABB& merge(const AABB& box) noexcept
		{
			min = componentMin(min, box.min);
			max = componentMax(max, box.max);
			return *this;
		}

		/// A copy grown to contain p.
		[[nodiscard]] constexpr AABB merged(const Vec3& p) const noexcept
		{
			AABB copy = *this;
			return copy.merge(p);
		}

		/// A copy grown to contain box.
		[[nodiscard]] constexpr AABB merged(const AABB& box) const noexcept
		{
			AABB copy = *this;
			return copy.merge(box);
		}

		/// @}

		/// @name transformed
		/// @{

		/// The AABB of the transformed box (Arvo, Graphics Gems, 1990). Each axis of the result
		/// starts from the translation, then each matrix element adds its smallest and its
		/// largest contribution: m * min or m * max, whichever is smaller. Same result as the
		/// box of the eight transformed corners, without transforming them.
		/// Grows with rotations: a spinning object has a box that "breathes".
		[[nodiscard]] constexpr AABB transformed(const Mat4& m) const noexcept
		{
			if (isEmpty())
				return *this;	// FLT_MAX times a scale would overflow

			Vec3 newMin = m[3].xyz();
			Vec3 newMax = newMin;
			for (std::size_t row = 0; row < 3; ++row)
				for (std::size_t col = 0; col < 3; ++col) {
					const float a = m[col][row] * min[col];
					const float b = m[col][row] * max[col];
					newMin[row] += a < b ? a : b;
					newMax[row] += a < b ? b : a;
				}
			return AABB(newMin, newMax);
		}

		/// @}

	private:
		// Ternaries rather than std::min / std::max: immune to the min and max macros of <windows.h>.
		[[nodiscard]] static constexpr Vec3 componentMin(const Vec3& a, const Vec3& b) noexcept
		{
			return Vec3(a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z);
		}

		[[nodiscard]] static constexpr Vec3 componentMax(const Vec3& a, const Vec3& b) noexcept
		{
			return Vec3(a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z);
		}
	};

	// inline: a non-template variable defined in a header.
	inline const AABB AABB::EMPTY{};

	/// Also used by GoogleTest: AABB(min: Vec3(1, 2, 3), max: Vec3(3, 6, 9)).
	inline std::ostream& operator<<(std::ostream& os, const AABB& b)
	{
		return os << "AABB(min: " << b.min << ", max: " << b.max << ')';
	}
}
