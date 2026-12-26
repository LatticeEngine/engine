#include "Renderer/Atmosphere.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace lattice::renderer {
	namespace {
		constexpr float kSunRadius = 0.00465f;	// of its disc, in radians
		constexpr std::uint32_t kSteps = 64;

		// height * (2 * radius + height): the square of the distance to the centre, minus the one of the ground.
		// Subtracting the squares would lose the digits.
		float aboveGround(float height) noexcept { return height * (2.0f * kPlanetRadius + height); }

		math::Vec3 exponential(const math::Vec3& v) noexcept { return { std::exp(v.x), std::exp(v.y), std::exp(v.z) }; }
	}

	math::Vec3 airExtinction(float height, float haze) noexcept
	{
		const float air = std::exp(-height / 8.0f);
		const float dust = std::exp(-height / 1.2f) * haze;
		const float ozone = std::max(0.0f, 1.0f - std::abs(height - 25.0f) / 15.0f);
		return math::Vec3(0.005802f, 0.013558f, 0.033100f) * air
			+ math::Vec3(0.004440f, 0.004440f, 0.004440f) * dust
			+ math::Vec3(0.000650f, 0.001881f, 0.000085f) * ozone;
	}

	float horizonCosine(float height) noexcept
	{
		return -std::sqrt(aboveGround(height)) / (kPlanetRadius + height);
	}

	float distanceToSpace(float height, float cosine) noexcept
	{
		const float along = (kPlanetRadius + height) * cosine;
		return std::sqrt(along * along + aboveGround(kAirHeight) - aboveGround(height)) - along;
	}

	math::Vec3 sunTransmittance(float height, float cosine, float haze) noexcept
	{
		height = std::clamp(height, 0.0f, kAirHeight);
		const float horizon = horizonCosine(height);
		const float visible = std::clamp((cosine - horizon) / (2.0f * kSunRadius) + 0.5f, 0.0f, 1.0f);
		if (visible == 0.0f)
			return { 0.0f, 0.0f, 0.0f };
		cosine = std::max(cosine, horizon);	// what is left of the disc is above

		// The dense air is at the start: the steps are small there, and larger and larger.
		const float length = distanceToSpace(height, cosine);
		const float start = aboveGround(height);
		math::Vec3 lost(0.0f);
		float from = 0.0f;
		for (std::uint32_t i = 1; i <= kSteps; ++i) {
			const float part = static_cast<float>(i) / static_cast<float>(kSteps);
			const float to = length * part * part;
			const float middle = (from + to) * 0.5f;
			const float above = std::max(0.0f, start + middle * middle + 2.0f * (kPlanetRadius + height) * middle * cosine);
			const float there = above / (std::sqrt(kPlanetRadius * kPlanetRadius + above) + kPlanetRadius);
			lost += airExtinction(there, haze) * (to - from);
			from = to;
		}
		return exponential(-lost) * visible;
	}
}
