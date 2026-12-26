#pragma once

/// @file
/// What the shaders that draw the sky read, byte for byte as in Shaders/Sky.hlsli (ADR-0025, section 3).

#include "Math/Matrix.h"
#include "Math/Vector.h"

namespace lattice::renderer {
	/// cbuffer Settings of LatticeSky.ps.hlsl and LatticeSkyMotion.ps.hlsl.
	struct SkyConstants {
		/// The direction of a pixel is forward + right * x + up * y, where x and y go from -1 to 1 on the screen.
		math::Vec3 right{ 1.0f, 0.0f, 0.0f };
		float height{ 0.0f };			///< of the camera above the ground, in kilometres, rounded to a metre
		math::Vec3 up{ 0.0f, 1.0f, 0.0f };
		float discSize{ 0.0f };			///< the distance between the centre and the edge of the sun, on a sphere of radius 1; 0: no disc
		math::Vec3 forward{ 0.0f, 0.0f, 1.0f };
		float discLuminance{ 0.0f };	///< of the disc, for 1 lux
		math::Vec3 toSun{ 0.0f, 1.0f, 0.0f };	///< of length 1
		float padding0{ 0.0f };
		math::Vec3 illuminance{ 0.0f, 0.0f, 0.0f };	///< of the sun above the air, in lux, times the exposure
		float padding1{ 0.0f };
		math::Vec2 pixelSize{ 0.0f, 0.0f };		///< on the screen, whose sides are 2; y is negative: rows go down
		math::Vec2 firstPixel{ 0.0f, 0.0f };	///< the top left corner on the screen, without the jitter
		math::Mat4 viewProjection;				///< without the jitter
		math::Mat4 previousViewProjection;		///< the one of the previous image
	};
	static_assert(sizeof(SkyConstants) == 224);
}
