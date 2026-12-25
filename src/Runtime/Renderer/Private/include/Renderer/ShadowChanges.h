#pragma once

/// @file
/// ShadowChanges: finds what changed among the objects that cast shadows, from one frame to the next
/// (ADR-0024, section 7).

#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

#include "Math/Matrix.h"
#include "Renderer/Mesh.h"
#include "Renderer/ShadowMaps.h"

namespace lattice::renderer {
	/// Compares the objects of a frame with those of the one before: call begin(), add() for each object, then end().
	class ShadowChanges {
	public:
		void begin();
		/// @param object Who it is: any address that stays the same as long as it is there.
		/// @param caster Its world matrix, its box and its radius.
		void add(const void* object, MeshHandle mesh, const ShadowObjectConstants& caster);
		/// Where each object that moved, or whose mesh changed, was and is; where those that appeared are, and where those
		/// that disappeared were. Valid until begin().
		[[nodiscard]] std::span<const ShadowChange> end();

	private:
		struct Known {
			MeshHandle mesh;
			math::Mat4 world;
			ShadowChange box;
			std::uint64_t frame{ 0 };	// the last one that had it
		};
		std::unordered_map<const void*, Known> _known;
		std::vector<ShadowChange> _changes;
		std::uint64_t _frame{ 0 };
	};
}
