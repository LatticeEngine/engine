#pragma once

/// @file
/// Reads glTF and GLB files, with cgltf (ADR-0026, section 3).

#include <filesystem>
#include <optional>
#include <vector>

#include "AssetTool/SourceModel.h"

namespace lattice::assettool {
	/// Reads the scene of a .gltf or .glb file: its nodes and their meshes. Every file it opens is added to
	/// files, the .bin ones included, even if it fails. Returns nothing if the file is damaged, or needs an
	/// extension the tool does not know: report.error then says why.
	[[nodiscard]] std::optional<SourceModel> readGltf(const std::filesystem::path& path, std::vector<std::filesystem::path>& files, Report& report);
}
