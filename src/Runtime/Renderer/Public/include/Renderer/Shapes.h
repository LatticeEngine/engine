#pragma once

/// @file
/// Simple shapes, ready for Renderer::createMesh (ADR-0021, section 2). Each one is centred on the
/// origin; to stretch one, scale its node.

#include <cstdint>

#include "Renderer/Mesh.h"

namespace lattice::renderer {
	/// A cube. Each face shows the whole image, upright on the four sides.
	/// @pre `size > 0`.
	[[nodiscard]] MeshData makeCube(float size = 1.0f);

	/// A sphere, cut like a globe: segments slices around the y axis, rings from top to bottom. The image
	/// goes once around it, its middle facing -z, its two ends meeting at +z.
	/// @pre `radius > 0`, `segments >= 3` and `rings >= 2`.
	[[nodiscard]] MeshData makeSphere(float radius = 0.5f, std::uint32_t segments = 32, std::uint32_t rings = 16);

	/// A flat rectangle facing up (+y), width along x and depth along z: a floor. It is invisible from
	/// below. It shows the whole image, whose top is at +z.
	/// @pre `width > 0` and `depth > 0`.
	[[nodiscard]] MeshData makePlane(float width = 1.0f, float depth = 1.0f);
}
