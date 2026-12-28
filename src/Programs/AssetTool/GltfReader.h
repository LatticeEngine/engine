#pragma once

/// @file
/// Reads glTF and GLB files, with cgltf (ADR-0026, section 3).

#include <filesystem>
#include <optional>
#include <vector>

#include "AssetTool/SourceModel.h"

namespace lattice::assettool {
	/// Reads the scene of a .gltf or .glb file: its nodes, their meshes, and the materials and images they
	/// use. Every file it opens is added to files, the .bin and the images included, even if it fails. Returns nothing if the file is damaged, misses
	/// an image, or needs an extension the tool does not know: report.error then says why.
	[[nodiscard]] std::optional<SourceModel> readGltf(const std::filesystem::path& path, std::vector<std::filesystem::path>& files, Report& report);
}
