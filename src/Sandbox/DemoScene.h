#pragma once

/// @file
/// The scene of the sandbox, as files (ADR-0029, step 5): written once by C++ code, then opened at each start.
///
/// The files are in src/Sandbox/Assets. Until the editor can save them, they are written again with:
///
///     lattice_app -write <folder of the project>/src/Sandbox/Assets

#include <filesystem>

#include "Scene/ComponentTypes.h"

namespace lattice::asset {
	class AssetManager;
}

namespace lattice::scene {
	class Scene;
}

namespace sandbox {
	/// The file of the scene, in the folder of the assets.
	inline constexpr const char* kDemoFile = "Demo.lscene";

	/// Every component that the scene can hold: those of the engine and those of the sandbox.
	[[nodiscard]] lattice::scene::ComponentTypes demoTypes();

	/// Writes the materials of the scene in folder: Floor, Crate, Plastic1 to Plastic5, Gold1 to Gold5, Bulb and Torch, each one a
	/// .lmaterial file.
	/// @return false if one could not be written, which the log says.
	[[nodiscard]] bool writeDemoMaterials(const std::filesystem::path& folder);

	/// Creates the nodes of the scene. They know their meshes and their materials by name.
	/// @param assets gives the models: their .lmotif files must be there.
	/// @return false if a model could not be loaded, which the log says.
	[[nodiscard]] bool makeDemo(lattice::scene::Scene& scene, lattice::asset::AssetManager& assets);

	/// Writes the materials, then the scene, in folder. Nothing is drawn: the scene is made apart, and forgotten.
	/// @return false if something is missing or could not be written, which the log says.
	[[nodiscard]] bool writeDemo(lattice::asset::AssetManager& assets, const std::filesystem::path& folder);

	/// Adds to scene the nodes of a .lscene file.
	/// @return false if it cannot be read, which the log says: nothing is added.
	[[nodiscard]] bool openDemo(lattice::scene::Scene& scene, const std::filesystem::path& file);
}
