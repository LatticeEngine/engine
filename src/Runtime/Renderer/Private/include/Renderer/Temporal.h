#pragma once

/// @file
/// The calculations of the temporal anti-aliasing made on the CPU (ADR-0023), and the constants of its
/// shaders.

#include <cstdint>

#include "Math/Vector.h"

namespace lattice::renderer {
	/// cbuffer Settings of Shaders/LatticeTemporal.cs.hlsl.
	struct TemporalConstants {
		std::uint32_t sceneWidth{ 0 };		///< in pixels
		std::uint32_t sceneHeight{ 0 };
		std::uint32_t windowWidth{ 0 };
		std::uint32_t windowHeight{ 0 };
		math::Vec2 jitter{ 0.0f, 0.0f };	///< in pixels of the scene, right and down
		float exposureRatio{ 1.0f };		///< the exposure of this frame / the one of the history
		std::uint32_t hasHistory{ 0 };		///< 0: nothing before this frame
	};
	static_assert(sizeof(TemporalConstants) == 32);

	/// cbuffer Settings of Shaders/LatticeToneMapping.ps.hlsl.
	struct ToneMappingConstants {
		float sharpness{ 0.0f };	///< 0: the image as it is
		float padding[3]{};
	};

	/// cbuffer Settings of Shaders/LatticeDepthCopy.ps.hlsl.
	struct DepthCopyConstants {
		math::Vec2 ratio{ 1.0f, 1.0f };	///< the size of the scene / the one of the window
		math::Vec2 padding{ 0.0f, 0.0f };
	};

	/// The size of the scene, in pixels, for a window of this size: rounded, and at least 1.
	[[nodiscard]] std::uint32_t scaledSize(std::uint32_t window, float scale) noexcept;

	/// How many places the jitter has before it starts again: 8 at full size, more below, so that each pixel
	/// of the window gets about 8 samples.
	[[nodiscard]] std::uint32_t jitterCount(float scale) noexcept;

	/// The place index of the jitter: the Halton sequence of bases 2 and 3, from -0.5 to 0.5 pixel.
	[[nodiscard]] math::Vec2 jitterAt(std::uint32_t index) noexcept;

	/// What the samplers of the materials add to their mipmap for this scale: log2(scale), rounded to a quarter.
	[[nodiscard]] float mipBiasFor(float scale) noexcept;
}
