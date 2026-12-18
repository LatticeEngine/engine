#pragma once

/// @file
/// NodeHandle: a reference to a node that detects its destruction (ADR-0012, section 3).

#include <cstdint>

namespace lattice::scene {
	/// A safe reference to a node (ADR-0012, section 3): the slot of the node in the scene, and the
	/// generation of that slot. The generation changes each time the slot is freed, so an old
	/// handle never reaches a new node that reuses the slot.
	///
	/// Generation 0 means "no node": NodeHandle{} is the null handle, never valid. The scene starts
	/// every slot at generation 1 and never gives generation 0 to a node.
	struct NodeHandle {
		std::uint32_t index{ 0 };	///< slot of the node in the scene
		std::uint32_t generation{ 0 };	///< generation of that slot; 0 is the null handle

		/// Same slot and same generation.
		[[nodiscard]] constexpr bool operator==(const NodeHandle& handle) const noexcept
		{
			return index == handle.index && generation == handle.generation;
		}
	};
}