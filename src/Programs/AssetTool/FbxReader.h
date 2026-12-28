#pragma once

/// @file
/// Reads FBX and OBJ files, with ufbx (ADR-0026, section 3).

#include <filesystem>
#include <optional>
#include <vector>

#include "AssetTool/SourceModel.h"

namespace lattice::assettool {
	/// Reads a .fbx or .obj file: its nodes, their meshes, and the materials and images they use. Every file
	/// it opens is added to files, the .mtl and the images included.
	///
	/// - The unit and the axes of an FBX file are converted: the model is in metres, y up. An OBJ file does not
	///   say its own, and is taken as it is.
	/// - Artists' files often name images by a path of their computer. An image that is not where the file
	///   says is taken beside the model.
	/// - Missing normals are computed: smooth where the file asks for it (the s lines of an OBJ), flat elsewhere.
	/// - A material without metal and roughness is converted to them.
	///
	/// Returns nothing if the file is damaged, or misses its .mtl or an image: report.error then says why.
	[[nodiscard]] std::optional<SourceModel> readFbx(const std::filesystem::path& path, std::vector<std::filesystem::path>& files, Report& report);
}
