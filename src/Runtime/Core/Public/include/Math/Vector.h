#pragma once

/// @file
/// Vec: 2D, 3D and 4D vectors, OGRE-style (ADR-0007, ADR-0009).

#include <cmath>
#include <concepts>
#include <cstddef>
#include <format>
#include <ostream>
#include <type_traits>

#include "LatticeAssert.h"
#include "Math/MathsGeneral.h"

namespace lattice::math {
	template<std::size_t N, typename T>
	class Vec;

	/// The components of a Vec: x, y (z, w), and the constants of each dimension.
	/// Storage only, one specialisation per dimension; the operations are in Vec.
	template<std::size_t N, typename T>
	struct VecBase;

	// ---- 2D -------------------------------------------------------------------

	/// Storage of Vec2: x, y and the 2D constants.
	template<typename T>
	struct VecBase<2, T> {
		T x{};	///< right
		T y{};	///< up

		constexpr VecBase() noexcept = default;
		/// From the two components.
		constexpr VecBase(T x_, T y_) noexcept : x(x_), y(y_) {}

		// A switch, not pointer arithmetic over &x: indexing across members is undefined behaviour.
		/// Component i: 0 is x, 1 is y.
		/// @pre `i < 2`.
		[[nodiscard]] constexpr T& operator[](std::size_t i) noexcept
		{
			LATTICE_ASSERT(i < 2, Math, "Vec2 index out of range");
			return i == 0 ? x : y;
		}

		/// @overload
		[[nodiscard]] constexpr const T& operator[](std::size_t i) const noexcept
		{
			LATTICE_ASSERT(i < 2, Math, "Vec2 index out of range");
			return i == 0 ? x : y;
		}

		static const Vec<2, T> ZERO;	///< (0, 0)
		static const Vec<2, T> UNIT_X;	///< (1, 0)
		static const Vec<2, T> UNIT_Y;	///< (0, 1)
		static const Vec<2, T> NEGATIVE_UNIT_X;	///< (-1, 0)
		static const Vec<2, T> NEGATIVE_UNIT_Y;	///< (0, -1)
		static const Vec<2, T> UNIT_SCALE;	///< (1, 1)
	};

	// ---- 3D -------------------------------------------------------------------

	/// Storage of Vec3: x, y, z, the 3D constants and crossProduct().
	template<typename T>
	struct VecBase<3, T> {
		T x{};	///< right
		T y{};	///< up
		T z{};	///< forward

		constexpr VecBase() noexcept = default;
		/// From the three components.
		constexpr VecBase(T x_, T y_, T z_) noexcept : x(x_), y(y_), z(z_) {}

		/// Component i: 0 is x, 1 is y, 2 is z.
		/// @pre `i < 3`.
		[[nodiscard]] constexpr T& operator[](std::size_t i) noexcept
		{
			LATTICE_ASSERT(i < 3, Math, "Vec3 index out of range");
			switch (i) {
			case 0: return x;
			case 1: return y;
			default: return z;
			}
		}

		/// @overload
		[[nodiscard]] constexpr const T& operator[](std::size_t i) const noexcept
		{
			LATTICE_ASSERT(i < 3, Math, "Vec3 index out of range");
			switch (i) {
			case 0: return x;
			case 1: return y;
			default: return z;
			}
		}

		/// The cross product: perpendicular to both vectors.
		/// Left-handed (ADR-0007): UNIT_X.crossProduct(UNIT_Y) == UNIT_Z (forward).
		[[nodiscard]] constexpr Vec<3, T> crossProduct(const VecBase& v) const noexcept;

		static const Vec<3, T> ZERO;	///< (0, 0, 0)
		static const Vec<3, T> UNIT_X;			///< right
		static const Vec<3, T> UNIT_Y;			///< up
		static const Vec<3, T> UNIT_Z;			///< forward
		static const Vec<3, T> NEGATIVE_UNIT_X;	///< left
		static const Vec<3, T> NEGATIVE_UNIT_Y;	///< down
		static const Vec<3, T> NEGATIVE_UNIT_Z;	///< backward
		static const Vec<3, T> UNIT_SCALE;	///< (1, 1, 1)
	};

	// ---- 4D -------------------------------------------------------------------

	/// Storage of Vec4: x, y, z, w and the 4D constants.
	template<typename T>
	struct VecBase<4, T> {
		T x{};	///< x
		T y{};	///< y
		T z{};	///< z
		T w{};	///< 1 for a point, 0 for a direction

		constexpr VecBase() noexcept = default;
		/// From the four components.
		constexpr VecBase(T x_, T y_, T z_, T w_) noexcept : x(x_), y(y_), z(z_), w(w_) {}

		/// Component i: 0 is x, 1 is y, 2 is z, 3 is w.
		/// @pre `i < 4`.
		[[nodiscard]] constexpr T& operator[](std::size_t i) noexcept
		{
			LATTICE_ASSERT(i < 4, Math, "Vec4 index out of range");
			switch (i) {
			case 0: return x;
			case 1: return y;
			case 2: return z;
			default: return w;
			}
		}

		/// @overload
		[[nodiscard]] constexpr const T& operator[](std::size_t i) const noexcept
		{
			LATTICE_ASSERT(i < 4, Math, "Vec4 index out of range");
			switch (i) {
			case 0: return x;
			case 1: return y;
			case 2: return z;
			default: return w;
			}
		}

		static const Vec<4, T> ZERO;	///< (0, 0, 0, 0)
		static const Vec<4, T> UNIT_SCALE;	///< (1, 1, 1, 1)
	};

	// ---- Operations, written once for every dimension ---------------------------

	/// A vector of N components of type T: a position, a direction, a size, a colour.
	///
	/// Named and used as in OGRE (ADR-0009): `v.dotProduct(w)`, `v.normalise()`,
	/// `Vec3::UNIT_X`. `v * w` and `v / w` are component-wise, as in GLSL and HLSL.
	/// Left-handed: X right, Y up, Z forward (ADR-0007). Use the aliases: Vec3, Vec2i, Vec4d...
	/// @tparam N 2, 3 or 4.
	/// @tparam T A signed arithmetic type (`float`, `double`, `int`).
	template<std::size_t N, typename T>
	class Vec : public VecBase<N, T> {
		static_assert(N >= 2 && N <= 4, "Vec only exists in 2, 3 and 4 dimensions");
		static_assert(std::is_arithmetic_v<T> && std::is_signed_v<T>,
			"Vec needs a signed arithmetic scalar type (NEGATIVE_UNIT_* would wrap around)");

	public:
		using Scalar = T;	///< the component type
		static constexpr std::size_t dims = N;	///< the number of components

		using VecBase<N, T>::VecBase;		///< Vec3(x, y, z)...
		/// Component i: 0 is x, 1 is y...
		/// @pre `i < N`.
		using VecBase<N, T>::operator[];

		constexpr Vec() noexcept = default;

		/// Every component set to s: Vec3(1.0f) == Vec3::UNIT_SCALE.
		constexpr explicit Vec(T s) noexcept
		{
			for (std::size_t i = 0; i < N; ++i)
				(*this)[i] = s;
		}

		/// Explicit conversion between scalar types: Vec2(windowSize) from a Vec2i.
		template<typename U>
		constexpr explicit Vec(const Vec<N, U>& v) noexcept
		{
			for (std::size_t i = 0; i < N; ++i)
				(*this)[i] = static_cast<T>(v[i]);
		}

		/// Vec4 from a Vec3 and a w: Vec4(position, 1.0f).
		constexpr Vec(const Vec<3, T>& v, T w_) noexcept requires (N == 4)
			: VecBase<N, T>(v.x, v.y, v.z, w_)
		{
		}

		/// @name Narrowing
		/// @{

		/// The first two components.
		[[nodiscard]] constexpr Vec<2, T> xy() const noexcept requires (N >= 3)
		{
			return Vec<2, T>(this->x, this->y);
		}

		/// The first three components: drops w.
		[[nodiscard]] constexpr Vec<3, T> xyz() const noexcept requires (N == 4)
		{
			return Vec<3, T>(this->x, this->y, this->z);
		}

		/// @}

		/// @name Comparison
		/// @{

		/// Exact, component by component. After a computation, use nearlyEqual instead.
		[[nodiscard]] constexpr bool operator==(const Vec& v) const noexcept
		{
			for (std::size_t i = 0; i < N; ++i)
				if ((*this)[i] != v[i])
					return false;
			return true;
		}

		/// Equal within epsilon, component by component.
		[[nodiscard]] constexpr bool nearlyEqual(const Vec& v, T epsilon) const noexcept
			requires std::floating_point<T>
		{
			for (std::size_t i = 0; i < N; ++i)
				if (!math::nearlyEqual((*this)[i], v[i], epsilon))
					return false;
			return true;
		}

		// Overload rather than a default argument: MSVC checks defaultEpsilon<int> eagerly.
		/// Equal within defaultEpsilon, component by component.
		[[nodiscard]] constexpr bool nearlyEqual(const Vec& v) const noexcept
			requires std::floating_point<T>
		{
			return nearlyEqual(v, defaultEpsilon<T>);
		}

		/// @}

		/// @name Arithmetic: compound assignments
		/// v * w and v / w are component-wise, as in GLSL and HLSL. The dot product is dotProduct().
		/// @{

		/// Adds v, component by component.
		constexpr Vec& operator+=(const Vec& v) noexcept
		{
			for (std::size_t i = 0; i < N; ++i)
				(*this)[i] += v[i];
			return *this;
		}

		/// Subtracts v, component by component.
		constexpr Vec& operator-=(const Vec& v) noexcept
		{
			for (std::size_t i = 0; i < N; ++i)
				(*this)[i] -= v[i];
			return *this;
		}

		/// Multiplies by v, component by component.
		constexpr Vec& operator*=(const Vec& v) noexcept
		{
			for (std::size_t i = 0; i < N; ++i)
				(*this)[i] *= v[i];
			return *this;
		}

		/// Float: dividing by zero gives inf or NaN (IEEE 754), as on the GPU.
		/// Int: dividing by zero is undefined behaviour, caught by an assert in Debug.
		constexpr Vec& operator/=(const Vec& v) noexcept
		{
			for (std::size_t i = 0; i < N; ++i) {
				if constexpr (std::is_integral_v<T>)
					LATTICE_ASSERT(v[i] != 0, Math, "Integer vector divided by zero");
				(*this)[i] /= v[i];
			}
			return *this;
		}

		/// Multiplies every component by s.
		constexpr Vec& operator*=(T s) noexcept
		{
			for (std::size_t i = 0; i < N; ++i)
				(*this)[i] *= s;
			return *this;
		}

		/// Divides every component by s.
		/// @pre `s != 0` for integer vectors.
		constexpr Vec& operator/=(T s) noexcept
		{
			if constexpr (std::is_integral_v<T>)
				LATTICE_ASSERT(s != 0, Math, "Integer vector divided by zero");
			for (std::size_t i = 0; i < N; ++i)
				(*this)[i] /= s;
			return *this;
		}

		/// @}

		/// @name Arithmetic: binary operators (copy, then compound assignment)
		/// @{

		/// Sum, component by component.
		[[nodiscard]] constexpr Vec operator+(const Vec& v) const noexcept { Vec r = *this; return r += v; }
		/// Difference, component by component.
		[[nodiscard]] constexpr Vec operator-(const Vec& v) const noexcept { Vec r = *this; return r -= v; }
		/// Product, component by component (not the dot product).
		[[nodiscard]] constexpr Vec operator*(const Vec& v) const noexcept { Vec r = *this; return r *= v; }
		/// Quotient, component by component.
		[[nodiscard]] constexpr Vec operator/(const Vec& v) const noexcept { Vec r = *this; return r /= v; }
		/// Every component multiplied by s.
		[[nodiscard]] constexpr Vec operator*(T s) const noexcept { Vec r = *this; return r *= s; }
		/// Every component divided by s.
		[[nodiscard]] constexpr Vec operator/(T s) const noexcept { Vec r = *this; return r /= s; }

		/// s * v, so that both orders work.
		[[nodiscard]] friend constexpr Vec operator*(T s, const Vec& v) noexcept { return v * s; }

		/// The opposite vector.
		[[nodiscard]] constexpr Vec operator-() const noexcept { return *this * T(-1); }
		/// The vector itself.
		[[nodiscard]] constexpr const Vec& operator+() const noexcept { return *this; }

		/// @}

		/// @name Geometry
		/// @{

		/// The dot product: sum of the products of the components.
		[[nodiscard]] constexpr T dotProduct(const Vec& v) const noexcept
		{
			T result{};
			for (std::size_t i = 0; i < N; ++i)
				result += (*this)[i] * v[i];
			return result;
		}

		/// The length squared, `dot(v, v)`.
		/// Preferred to length() for comparing distances: no square root, and constexpr.
		[[nodiscard]] constexpr T squaredLength() const noexcept { return dotProduct(*this); }

		/// The length, `sqrt(dot(v, v))`. Returns a double for integer vectors.
		/// @note Fast, but not protected against overflow and underflow (ADR-0007, Consequences).
		[[nodiscard]] auto length() const noexcept { return std::sqrt(squaredLength()); }

		/// The distance to v, squared (see squaredLength()).
		[[nodiscard]] constexpr T squaredDistance(const Vec& v) const noexcept { return (*this - v).squaredLength(); }
		/// The distance to v.
		[[nodiscard]] auto distance(const Vec& v) const noexcept { return (*this - v).length(); }

		/// Normalises in place and returns the previous length.
		/// @pre The vector is not zero: that is almost always a bug, caught here in Debug.
		///      When a zero vector is legitimate, use safeNormalisedCopy().
		T normalise() noexcept requires std::floating_point<T>
		{
			const T len = length();
			LATTICE_ASSERT(len > T(0), Math, "Cannot normalise a zero vector");
			*this /= len;
			return len;
		}

		/// A normalised copy; the vector itself does not change.
		/// @pre The vector is not zero (see normalise()).
		[[nodiscard]] Vec normalisedCopy() const noexcept requires std::floating_point<T>
		{
			Vec r = *this;
			r.normalise();
			return r;
		}

		/// Returns fallback when the vector has no direction (e.g. a player standing still).
		[[nodiscard]] Vec safeNormalisedCopy(const Vec& fallback) const noexcept requires std::floating_point<T>
		{
			const T len = length();
			if (len == T(0))
				return fallback;
			return *this / len;
		}
		/// @}
	};

	// ---- Definitions that need Vec to be complete -------------------------------

	template<typename T>
	constexpr Vec<3, T> VecBase<3, T>::crossProduct(const VecBase& v) const noexcept
	{
		return Vec<3, T>(
			y * v.z - z * v.y,
			z * v.x - x * v.z,
			x * v.y - y * v.x);
	}

	// Constants: constant-initialised (constexpr constructors), so no static init order issue.
	template<typename T> const Vec<2, T> VecBase<2, T>::ZERO(T(0), T(0));
	template<typename T> const Vec<2, T> VecBase<2, T>::UNIT_X(T(1), T(0));
	template<typename T> const Vec<2, T> VecBase<2, T>::UNIT_Y(T(0), T(1));
	template<typename T> const Vec<2, T> VecBase<2, T>::NEGATIVE_UNIT_X(T(-1), T(0));
	template<typename T> const Vec<2, T> VecBase<2, T>::NEGATIVE_UNIT_Y(T(0), T(-1));
	template<typename T> const Vec<2, T> VecBase<2, T>::UNIT_SCALE(T(1), T(1));

	template<typename T> const Vec<3, T> VecBase<3, T>::ZERO(T(0), T(0), T(0));
	template<typename T> const Vec<3, T> VecBase<3, T>::UNIT_X(T(1), T(0), T(0));
	template<typename T> const Vec<3, T> VecBase<3, T>::UNIT_Y(T(0), T(1), T(0));
	template<typename T> const Vec<3, T> VecBase<3, T>::UNIT_Z(T(0), T(0), T(1));
	template<typename T> const Vec<3, T> VecBase<3, T>::NEGATIVE_UNIT_X(T(-1), T(0), T(0));
	template<typename T> const Vec<3, T> VecBase<3, T>::NEGATIVE_UNIT_Y(T(0), T(-1), T(0));
	template<typename T> const Vec<3, T> VecBase<3, T>::NEGATIVE_UNIT_Z(T(0), T(0), T(-1));
	template<typename T> const Vec<3, T> VecBase<3, T>::UNIT_SCALE(T(1), T(1), T(1));

	template<typename T> const Vec<4, T> VecBase<4, T>::ZERO(T(0), T(0), T(0), T(0));
	template<typename T> const Vec<4, T> VecBase<4, T>::UNIT_SCALE(T(1), T(1), T(1), T(1));

	// ---- Printing ---------------------------------------------------------------

	/// Also used by GoogleTest to print readable failures: Vec3(1, 2, 3).
	template<std::size_t N, typename T>
	std::ostream& operator<<(std::ostream& os, const Vec<N, T>& v)
	{
		os << "Vec" << N << '(';
		for (std::size_t i = 0; i < N; ++i)
			os << (i > 0 ? ", " : "") << v[i];
		return os << ')';
	}

	// ---- Aliases ----------------------------------------------------------------

	using Vec2 = Vec<2, float>;	///< 2D float vector
	using Vec3 = Vec<3, float>;	///< 3D float vector: positions, directions
	using Vec4 = Vec<4, float>;	///< 4D float vector: homogeneous coordinates, colours

	using Vec2d = Vec<2, double>;	///< 2D double vector
	using Vec3d = Vec<3, double>;	///< 3D double vector
	using Vec4d = Vec<4, double>;	///< 4D double vector

	using Vec2i = Vec<2, int>;	///< 2D int vector: sizes, pixel coordinates
	using Vec3i = Vec<3, int>;	///< 3D int vector: grid cells
	using Vec4i = Vec<4, int>;	///< 4D int vector
}

/// std::format support, so vectors can be logged: LATTICE_LOG_INFO(Core, "{}", v).
/// The format spec applies to each component: "{:.2f}" gives Vec3(1.00, 2.00, 3.00).
template<std::size_t N, typename T>
struct std::formatter<lattice::math::Vec<N, T>, char> : std::formatter<T, char> {
	/// Writes the components, each with the format spec.
	template<typename FormatContext>
	auto format(const lattice::math::Vec<N, T>& v, FormatContext& ctx) const
	{
		auto out = std::format_to(ctx.out(), "Vec{}(", N);
		for (std::size_t i = 0; i < N; ++i) {
			if (i > 0)
				out = std::format_to(out, ", ");
			ctx.advance_to(out);
			out = std::formatter<T, char>::format(v[i], ctx);
		}
		return std::format_to(out, ")");
	}
};
