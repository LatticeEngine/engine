#pragma once

/// @file
/// Time: the times of the current frame, read-only for the game (ADR-0013, section 6).

#include <cstdint>

namespace lattice::core {
	/// The times of the current frame, filled by the application before the updates.
	struct Time {
		float deltaTime = 0.0f;			///< Duration of this frame in seconds, clamped (0.25 s at most).
		float fixedDeltaTime = 0.0f;	///< The fixed step, in seconds (1/50 by default).
		double elapsed = 0.0;			///< Seconds since the start. A double: a float loses the milliseconds after a few hours.
		std::uint64_t frameCount = 0;	///< Frames since the start.
		float fixedAlpha = 0.0f;		///< Position between the last two fixed steps, in [0, 1), to interpolate the rendering.
	};
}
