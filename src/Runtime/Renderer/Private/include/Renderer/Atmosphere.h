#pragma once

/// @file
/// The air of the Earth: how much light it takes on its way (ADR-0025, section 3). The same formulas are in
/// Shaders/Atmosphere.hlsli, for the images of the sky. Everything is in kilometres: in metres, a float would
/// only be right to half a metre at the surface of the planet.

#include "Math/Vector.h"

namespace lattice::renderer {
	inline constexpr float kPlanetRadius = 6360.0f;	///< from its centre to the ground
	inline constexpr float kAirHeight = 100.0f;		///< above, there is no air left

	/// The part of the red, green and blue light lost in one kilometre of air.
	/// @param height Above the ground, from 0 to kAirHeight.
	/// @param haze How much dust there is: 1 for a clear day, 0 for none.
	[[nodiscard]] math::Vec3 airExtinction(float height, float haze) noexcept;

	/// The cosine of the angle between the vertical and the horizon: 0 on the ground, a little below higher up. A
	/// direction with a smaller one meets the ground.
	[[nodiscard]] float horizonCosine(float height) noexcept;

	/// How far the air goes in a direction that does not meet the ground.
	/// @param cosine Of the angle between the direction and the vertical: 1 is up.
	[[nodiscard]] float distanceToSpace(float height, float cosine) noexcept;

	/// The part of the light of the sun that gets through the air. It fades to 0 while the disc of the sun crosses
	/// the horizon.
	/// @param height Of the point that receives it; outside of 0 to kAirHeight, the closest of the two.
	/// @param cosine Of the angle between the direction of the sun and the vertical.
	[[nodiscard]] math::Vec3 sunTransmittance(float height, float cosine, float haze) noexcept;
}
