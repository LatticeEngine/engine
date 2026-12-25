#pragma once

/// @file
/// The calculation of the automatic exposure (ADR-0022, section 8). The GPU counts the pixels by
/// brightness; everything else is here, on the CPU.

#include <array>
#include <cstdint>
#include <optional>

namespace lattice::renderer {
	/// Steps of a Histogram: a quarter of an EV each.
	inline constexpr std::uint32_t kHistogramSteps = 128;
	inline constexpr float kHistogramMin = -8.0f;	///< EV100 where the first step starts; it also counts what is darker
	inline constexpr float kHistogramMax = 24.0f;	///< EV100 where the last one ends; it also counts what is brighter

	/// How many pixels there are in each step of brightness. It is the brightness of the scene, not of the
	/// image: the exposure it was drawn with changes nothing.
	using Histogram = std::array<std::uint32_t, kHistogramSteps>;

	/// cbuffer Settings of Shaders/LatticeHistogram.cs.hlsl.
	struct HistogramConstants {
		std::uint32_t width{ 0 };		///< of the image, in pixels
		std::uint32_t height{ 0 };
		float exposure{ 1.0f };			///< Camera::exposureFactor() the image was drawn with
		std::uint32_t hasDepth{ 0 };	///< 0: every pixel counts
		float firstStep{ kHistogramMin };
		float stepsPerEv{ kHistogramSteps / (kHistogramMax - kHistogramMin) };
		std::array<std::uint32_t, 2> padding{};
	};
	static_assert(sizeof(HistogramConstants) == 32);

	/// The average brightness, in EV100: the exposure that shows it as a middle grey. The darkest 10 % and
	/// the brightest 10 % are left out: a small lamp or a dark corner changes nothing. Empty if there is
	/// no pixel.
	[[nodiscard]] std::optional<float> measureExposure(const Histogram& histogram) noexcept;

	/// current, moved towards target for a time in seconds, never past it. The speeds are in EV per
	/// second: toBright when target is higher, toDark when it is lower.
	[[nodiscard]] float approachExposure(float current, float target, float toBright, float toDark, float seconds) noexcept;
}
