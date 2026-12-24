#pragma once

/// @file
/// Conversions between linear colours, the ones the engine computes with, and sRGB, the ones image
/// files and image editors use (ADR-0020, section 4).

#include <cmath>
#include <concepts>

#include "Math/Vector.h"

namespace lattice::math {
	/// One sRGB channel, in [0, 1], to linear. The curve of the standard (IEC 61966-2-1): a short
	/// straight line near black, then a power.
	template<std::floating_point T>
	[[nodiscard]] T srgbToLinear(T value) noexcept
	{
		if (value <= T(0.04045))
			return value / T(12.92);
		return std::pow((value + T(0.055)) / T(1.055), T(2.4));
	}

	/// One linear channel, in [0, 1], to sRGB: the inverse of srgbToLinear.
	template<std::floating_point T>
	[[nodiscard]] T linearToSrgb(T value) noexcept
	{
		if (value <= T(0.0031308))
			return value * T(12.92);
		return T(1.055) * std::pow(value, T(1) / T(2.4)) - T(0.055);
	}

	/// A colour picked in an image editor to the linear one the engine expects: x, y, z are red,
	/// green, blue. w, the alpha, is not a colour: it does not change.
	[[nodiscard]] inline Vec4 srgbToLinear(const Vec4& color) noexcept
	{
		return Vec4(srgbToLinear(color.x), srgbToLinear(color.y), srgbToLinear(color.z), color.w);
	}

	/// The inverse: a linear colour to sRGB, alpha unchanged.
	[[nodiscard]] inline Vec4 linearToSrgb(const Vec4& color) noexcept
	{
		return Vec4(linearToSrgb(color.x), linearToSrgb(color.y), linearToSrgb(color.z), color.w);
	}
}
