#pragma once

/// @file
/// The components of this module, for the editor and the scene files (ADR-0029, section 3).

namespace lattice::scene {
	class ComponentTypes;
}

namespace lattice::renderer {
	/// Adds the components of this module: Light, Camera, Sky and MeshComponent. Not Transform, which they need: call
	/// scene::registerComponents too.
	void registerComponents(scene::ComponentTypes& types);
}
