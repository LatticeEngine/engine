#pragma once

/// @file
/// Scalar helpers shared by the math types: tolerance, approximate comparison, angles (ADR-0007).

#include <cmath>
#include <concepts>
#include <numbers>

namespace lattice::math {
	/// Default tolerance for approximate comparisons. Absolute, so suited to values
	/// close to 1; it becomes too strict for large coordinates (see ADR-0007, Consequences).
	template<std::floating_point T>
	inline constexpr T defaultEpsilon = T(1e-5);

	/// Approximate comparison of two scalars, |a - b| <= epsilon.
	/// Not transitive, which is why operator== stays exact everywhere.
	template<std::floating_point T>
	[[nodiscard]] constexpr bool nearlyEqual(T a, T b, T epsilon = defaultEpsilon<T>) noexcept
	{
		const T diff = a - b;
		return (diff < T(0) ? -diff : diff) <= epsilon;
	}

	/// Degrees to radians. No wrapping: 720 degrees gives 4 pi.
	/// @note The math API only takes radians: the caller converts (ADR-0007, section 6).
	template<std::floating_point T>
	[[nodiscard]] constexpr T toRadians(T degrees) noexcept
	{
		return degrees * (std::numbers::pi_v<T> / T(180));
	}

	/// Radians to degrees. No wrapping: 4 pi gives 720 degrees.
	template<std::floating_point T>
	[[nodiscard]] constexpr T toDegrees(T radians) noexcept
	{
		return radians * (T(180) / std::numbers::pi_v<T>);
	}
}
