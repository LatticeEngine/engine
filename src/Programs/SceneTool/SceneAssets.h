#pragma once

/// @file
/// The files that a scene needs, for the package of a game (ADR-0029, section 10).

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace lattice::scenetool {
	/// The files of the folder of the assets that a scene uses: itself, its models, its materials and their images, and the scenes that it names,
	/// with what they use.
	///
	/// Every text of its components is looked at, those of the game too: "Cars/Car.lmotif:Wheel" and "Second.lscene" are files if the folder
	/// has them. A file that the code of the game asks for by itself is not found.
	/// @param scene its path in assets.
	/// @return The paths in assets, in alphabetical order. Nothing if a scene or a material cannot be read, which the log says.
	[[nodiscard]] std::optional<std::vector<std::string>> assetsOf(const std::filesystem::path& scene, const std::filesystem::path& assets);
}
