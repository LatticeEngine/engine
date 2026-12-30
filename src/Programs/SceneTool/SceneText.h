#pragma once

/// @file
/// What a .lscene file holds, as text.

#include <string>

#include "Asset/SceneFile.h"

namespace lattice::scenetool {
	/// One line for each node, then one for each of its components, then one for each value:
	///
	/// ```
	/// node 0000000000000007 "post"
	/// 	Transform
	/// 		position: 1 2.5 -3
	/// 		interpolated: false
	/// node 00000000000004d2 "lamp" in 0000000000000007 (inactive)
	/// 	Light
	/// 		type: "Point"
	/// 		intensity: 800
	/// ```
	///
	/// The ids are in hexadecimal, always 16 digits. The nodes are not indented below their parent: a node that changes parent is one
	/// line that changes, and not all the ones below it. A number has as many digits as it takes to find it again.
	[[nodiscard]] std::string toText(const asset::SceneData& scene);
}
