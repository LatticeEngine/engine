#pragma once

/// @file
/// Quaternion: rotations, with x, y, z, w order (ADR-0008, section 7).

#include <cmath>
#include <format>
#include <ostream>
#include <type_traits>

#include "LatticeAssert.h"
#include "Math/MathsGeneral.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"

namespace lattice::math {

	/// Rotation quaternion (ADR-0008, section 7).
	/// Components in the order x, y, z, w: vector part first, scalar part last, in members
	/// and in memory (glTF, DirectXMath, float4 on the GPU). OGRE and GLM put w first.
	/// For a rotation of angle a about a unit axis: (axis * sin(a / 2), cos(a / 2)).
	template<typename T>
	class Quaternion {
		static_assert(std::is_floating_point_v<T>, "Quaternion needs a floating-point scalar type");

	public:
		T x;	///< vector part, x
		T y;	///< vector part, y
		T z;	///< vector part, z
		T w;	///< scalar part: cos(angle / 2)

		/// @name Construction
		/// @{

		/// The identity, "no rotation": angle 0, so sin(0) = 0 and cos(0) = 1.
		constexpr Quaternion() noexcept : x(0), y(0), z(0), w(1) {}

		/// Same order as the members: w last.
		constexpr Quaternion(T x_, T y_, T z_, T w_) noexcept : x(x_), y(y_), z(z_), w(w_) {}

		static const Quaternion IDENTITY;	///< (0, 0, 0, 1): no rotation

		/// @}

		/// @name Factories
		/// @{

		/// Rotation of angle radians about a unit axis, in the same direction as the matrices
		/// (ADR-0007, section 7): (axis * sin(angle / 2), cos(angle / 2)).
		[[nodiscard]] static Quaternion fromAxisAngle(const Vec<3, T>& axis, T angle) noexcept
		{
			LATTICE_ASSERT(math::nearlyEqual(axis.squaredLength(), T(1)), Math, "Rotation axis must be unit length");
			const T halfAngle = angle / T(2);
			const T s = std::sin(halfAngle);
			return Quaternion(axis.x * s, axis.y * s, axis.z * s, std::cos(halfAngle));
		}

		/// The matrix must be a pure rotation (orthonormal, determinant +1).
		/// Shepperd's method: start from the largest of w, x, y, z, so that the division
		/// below is never by a value close to 0 (e.g. w = 0 for a half turn).
		[[nodiscard]] static Quaternion fromRotationMatrix(const Mat<3, T>& m) noexcept
		{
			LATTICE_ASSERT(math::nearlyEqual(m.determinant(), T(1), T(1e-3)), Math, "Matrix must be a pure rotation");

			// rRC = row R, column C (m is indexed [column][row]).
			const T r00 = m[0][0], r01 = m[1][0], r02 = m[2][0];
			const T r10 = m[0][1], r11 = m[1][1], r12 = m[2][1];
			const T r20 = m[0][2], r21 = m[1][2], r22 = m[2][2];
			const T trace = r00 + r11 + r22;

			Quaternion q;
			if (trace > T(0)) {
				const T s = std::sqrt(trace + T(1)) * T(2);		// s = 4w
				q = Quaternion((r21 - r12) / s, (r02 - r20) / s, (r10 - r01) / s, s / T(4));
			}
			else if (r00 > r11 && r00 > r22) {
				const T s = std::sqrt(T(1) + r00 - r11 - r22) * T(2);	// s = 4x
				q = Quaternion(s / T(4), (r01 + r10) / s, (r02 + r20) / s, (r21 - r12) / s);
			}
			else if (r11 > r22) {
				const T s = std::sqrt(T(1) + r11 - r00 - r22) * T(2);	// s = 4y
				q = Quaternion((r01 + r10) / s, s / T(4), (r12 + r21) / s, (r02 - r20) / s);
			}
			else {
				const T s = std::sqrt(T(1) + r22 - r00 - r11) * T(2);	// s = 4z
				q = Quaternion((r02 + r20) / s, (r12 + r21) / s, s / T(4), (r10 - r01) / s);
			}
			// Removes the rounding errors of the matrix, so the result is a valid rotation.
			q.normalise();
			return q;
		}

		/// Rotations about X (pitch), Y (yaw) and Z (roll), applied in the order roll, then pitch,
		/// then yaw: fromEuler(p, y, r) == Y(y) * X(p) * Z(r) (ADR-0008, section 7).
		[[nodiscard]] static Quaternion fromEuler(T pitch, T yaw, T roll) noexcept
		{
			return fromAxisAngle(Vec<3, T>::UNIT_Y, yaw)
				* fromAxisAngle(Vec<3, T>::UNIT_X, pitch)
				* fromAxisAngle(Vec<3, T>::UNIT_Z, roll);
		}

		/// The angles that fromEuler takes to make this rotation, in radians: pitch, yaw, roll. Several ones give the same rotation: the pitch
		/// is between -pi/2 and pi/2. Straight up or down, the yaw and the roll turn around the same axis: the roll is then 0.
		/// *this must be a rotation (unit length).
		[[nodiscard]] Vec<3, T> toEuler() const noexcept
		{
			const Vec<3, T> right = *this * Vec<3, T>::UNIT_X;
			const Vec<3, T> up = *this * Vec<3, T>::UNIT_Y;
			const Vec<3, T> forward = *this * Vec<3, T>::UNIT_Z;	// (sin yaw cos pitch, -sin pitch, cos yaw cos pitch)
			const T sine = -forward.y < T(-1) ? T(-1) : (-forward.y > T(1) ? T(1) : -forward.y);	// rounding can go past 1
			if (std::abs(sine) > T(0.99999))
				return Vec<3, T>(std::asin(sine), std::atan2(-right.z, right.x), T(0));
			return Vec<3, T>(std::asin(sine), std::atan2(forward.x, forward.z), std::atan2(right.y, up.y));
		}

		/// @}

		/// @name Comparisons
		/// @{

		/// Exact, component by component. q and -q are the same rotation but compare
		/// different here: to compare rotations, use sameRotation().
		[[nodiscard]] constexpr bool operator==(const Quaternion& q) const noexcept
		{
			return x == q.x && y == q.y && z == q.z && w == q.w;
		}

		/// Equal within epsilon, component by component (q and -q differ: see sameRotation()).
		[[nodiscard]] constexpr bool nearlyEqual(const Quaternion& q, T epsilon) const noexcept
		{
			return math::nearlyEqual(x, q.x, epsilon) && math::nearlyEqual(y, q.y, epsilon)
				&& math::nearlyEqual(z, q.z, epsilon) && math::nearlyEqual(w, q.w, epsilon);
		}

		/// Equal within defaultEpsilon, component by component.
		[[nodiscard]] constexpr bool nearlyEqual(const Quaternion& q) const noexcept
		{
			return nearlyEqual(q, defaultEpsilon<T>);
		}

		/// True when both quaternions describe the same rotation, including q and -q
		/// (double cover): for unit quaternions, |dot| is 1 exactly in that case.
		[[nodiscard]] constexpr bool sameRotation(const Quaternion& q, T epsilon) const noexcept
		{
			const T dot = dotProduct(q);
			return math::nearlyEqual(dot < T(0) ? -dot : dot, T(1), epsilon);
		}

		/// @overload
		[[nodiscard]] constexpr bool sameRotation(const Quaternion& q) const noexcept
		{
			return sameRotation(q, defaultEpsilon<T>);
		}

		/// @}

		/// @name Negation
		/// @{

		/// -q is the same rotation as q, with the opposite sign on every component.
		[[nodiscard]] constexpr Quaternion operator-() const noexcept
		{
			return Quaternion(-x, -y, -z, -w);
		}

		/// @}

		/// @name Vector-like members, named as for Vec
		/// @{

		/// The 4D dot product. For unit quaternions, |dot| is the cosine of half the angle between them.
		[[nodiscard]] constexpr T dotProduct(const Quaternion& q) const noexcept
		{
			return x * q.x + y * q.y + z * q.z + w * q.w;
		}

		/// The length squared: 1 for a rotation.
		[[nodiscard]] constexpr T squaredLength() const noexcept { return dotProduct(*this); }

		/// The length: 1 for a rotation.
		[[nodiscard]] T length() const noexcept { return std::sqrt(squaredLength()); }

		/// Normalises in place and returns the previous length.
		T normalise() noexcept
		{
			const T len = length();
			LATTICE_ASSERT(len > T(0), Math, "Cannot normalise a zero quaternion");
			const T invLen = T(1) / len;
			x *= invLen;
			y *= invLen;
			z *= invLen;
			w *= invLen;
			return len;
		}

		/// A normalised copy; the quaternion itself does not change.
		[[nodiscard]] Quaternion normalisedCopy() const noexcept
		{
			Quaternion q = *this;
			q.normalise();
			return q;
		}

		/// @}

		/// @name Conjugate and inverse
		/// @{

		/// Negates the vector part: for a unit quaternion, the opposite rotation.
		[[nodiscard]] constexpr Quaternion conjugate() const noexcept
		{
			return Quaternion(-x, -y, -z, w);
		}

		/// conjugate / squaredLength: valid for any non-zero quaternion.
		/// For a rotation (unit length), conjugate() gives the same result, cheaper.
		[[nodiscard]] constexpr Quaternion inverse() const noexcept
		{
			const T sqLen = squaredLength();
			LATTICE_ASSERT(sqLen > T(0), Math, "Cannot invert a zero quaternion");
			const T invSqLen = T(1) / sqLen;
			return Quaternion(-x * invSqLen, -y * invSqLen, -z * invSqLen, w * invSqLen);
		}

		/// @}

		/// @name Composition
		/// @{

		/// Hamilton product. Composes like the matrices: q is applied first, then *this.
		/// With v = (x, y, z): (v1, w1) * (v2, w2) = (w1 v2 + w2 v1 + v1 x v2, w1 w2 - v1 . v2).
		[[nodiscard]] constexpr Quaternion operator*(const Quaternion& q) const noexcept
		{
			return Quaternion(
				w * q.x + q.w * x + (y * q.z - z * q.y),
				w * q.y + q.w * y + (z * q.x - x * q.z),
				w * q.z + q.w * z + (x * q.y - y * q.x),
				w * q.w - (x * q.x + y * q.y + z * q.z));
		}

		/// *this = *this * q: q is applied first.
		constexpr Quaternion& operator*=(const Quaternion& q) noexcept
		{
			*this = *this * q;
			return *this;
		}

		/// @}

		/// @name Rotating a vector
		/// @{

		/// Same result as q * (v, 0) * conjugate(q), with two cross products instead of two
		/// Hamilton products: t = 2 (u x v), then v + w t + u x t, where u = (x, y, z).
		/// *this must be a rotation: unit length, with the tolerance of ADR-0008, section 7.
		[[nodiscard]] Vec<3, T> operator*(const Vec<3, T>& v) const noexcept
		{
			LATTICE_ASSERT(math::nearlyEqual(squaredLength(), T(1), T(1e-3)), Math, "Quaternion must be unit length to rotate a vector");
			const Vec<3, T> u(x, y, z);
			const Vec<3, T> t = T(2) * u.crossProduct(v);
			return v + w * t + u.crossProduct(t);
		}

		/// @}

		/// @name Conversions
		/// @{

		/// For a Mat4, use Mat4(q.toRotationMatrix()). *this must be a rotation (unit length).
		[[nodiscard]] Mat<3, T> toRotationMatrix() const noexcept
		{
			LATTICE_ASSERT(math::nearlyEqual(squaredLength(), T(1), T(1e-3)), Math, "Quaternion must be unit length to build a rotation matrix");
			const T xx = x * x, yy = y * y, zz = z * z;
			const T xy = x * y, xz = x * z, yz = y * z;
			const T wx = w * x, wy = w * y, wz = w * z;

			return Mat<3, T>::fromRows(
				Vec<3, T>(T(1) - T(2) * (yy + zz), T(2) * (xy - wz), T(2) * (xz + wy)),
				Vec<3, T>(T(2) * (xy + wz), T(1) - T(2) * (xx + zz), T(2) * (yz - wx)),
				Vec<3, T>(T(2) * (xz - wy), T(2) * (yz + wx), T(1) - T(2) * (xx + yy)));
		}

		/// angle in [0, 2 pi]. q and -q give two different pairs for the same rotation
		/// (angle and 2 pi - angle, axis and -axis). For "no rotation", the axis is UNIT_X.
		/// *this must be a rotation (unit length).
		void toAxisAngle(Vec<3, T>& axis, T& angle) const noexcept
		{
			LATTICE_ASSERT(math::nearlyEqual(squaredLength(), T(1), T(1e-3)), Math, "Quaternion must be unit length to extract an axis and an angle");
			// Rounding can push |w| a hair above 1, where acos is undefined.
			const T cw = w > T(1) ? T(1) : (w < T(-1) ? T(-1) : w);
			angle = T(2) * std::acos(cw);

			// sin(angle / 2) = length of the vector part.
			const T s = std::sqrt(x * x + y * y + z * z);
			if (s < defaultEpsilon<T>) {
				axis = Vec<3, T>::UNIT_X;
				return;
			}
			axis = Vec<3, T>(x / s, y / s, z / s);
		}

		/// @}

		/// @name Interpolation
		/// @{

		/// Spherical interpolation: constant angular speed. Takes the shortest path
		/// (b is negated when a . b < 0). t is not clamped.
		[[nodiscard]] static Quaternion slerp(const Quaternion& a, const Quaternion& b, T t) noexcept
		{
			Quaternion end = b;
			T cosAngle = a.dotProduct(b);
			if (cosAngle < T(0)) {
				end = -b;
				cosAngle = -cosAngle;
			}

			// Nearly the same rotation: sin(angle) is close to 0, nlerp is just as accurate.
			if (cosAngle > T(1) - T(1e-4))
				return blendNormalised(a, end, t);

			const T angle = std::acos(cosAngle);
			const T invSin = T(1) / std::sin(angle);
			const T wa = std::sin((T(1) - t) * angle) * invSin;
			const T wb = std::sin(t * angle) * invSin;
			return Quaternion(wa * a.x + wb * end.x, wa * a.y + wb * end.y,
				wa * a.z + wb * end.z, wa * a.w + wb * end.w);
		}

		/// Normalised linear interpolation: cheaper than slerp, same path, but not constant
		/// speed. Takes the shortest path. t is not clamped.
		[[nodiscard]] static Quaternion nlerp(const Quaternion& a, const Quaternion& b, T t) noexcept
		{
			return blendNormalised(a, a.dotProduct(b) < T(0) ? -b : b, t);
		}

		/// @}

	private:
		// (1 - t) a + t b, normalised. The caller has already chosen the sign of b.
		[[nodiscard]] static Quaternion blendNormalised(const Quaternion& a, const Quaternion& b, T t) noexcept
		{
			const T u = T(1) - t;
			return Quaternion(u * a.x + t * b.x, u * a.y + t * b.y,
				u * a.z + t * b.z, u * a.w + t * b.w).normalisedCopy();
		}
	};

	/// @cond
	template<typename T>
	const Quaternion<T> Quaternion<T>::IDENTITY{};
	/// @endcond

	// ---- Printing ---------------------------------------------------------------

	/// Also used by GoogleTest to print readable failures: Quat(0, 0, 0, 1).
	template<typename T>
	std::ostream& operator<<(std::ostream& os, const Quaternion<T>& q)
	{
		return os << "Quat(" << q.x << ", " << q.y << ", " << q.z << ", " << q.w << ')';
	}

	// ---- Aliases ----------------------------------------------------------------

	using Quat = Quaternion<float>;	///< the usual quaternion
	using Quatd = Quaternion<double>;	///< double precision
}

/// std::format support: the format spec applies to each component,
/// "{:.2f}" gives Quat(0.00, 0.00, 0.00, 1.00).
template<typename T>
struct std::formatter<lattice::math::Quaternion<T>, char> : std::formatter<T, char> {
	/// Writes x, y, z, w, each with the format spec.
	template<typename FormatContext>
	auto format(const lattice::math::Quaternion<T>& q, FormatContext& ctx) const
	{
		auto out = std::format_to(ctx.out(), "Quat(");
		const T components[4] = { q.x, q.y, q.z, q.w };
		for (int i = 0; i < 4; ++i) {
			if (i > 0)
				out = std::format_to(out, ", ");
			ctx.advance_to(out);
			out = std::formatter<T, char>::format(components[i], ctx);
		}
		return std::format_to(out, ")");
	}
};
