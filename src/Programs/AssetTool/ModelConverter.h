#pragma once

/// @file
/// Turns a model into a motif, whatever the format it comes from (ADR-0026, sections 3 and 4).

#include <optional>

#include "Asset/MotifFile.h"
#include "AssetTool/SourceModel.h"

namespace lattice::assettool {
	struct ConvertOptions {
		float scale{ 1.0f };	///< metres in one unit of the SourceModel, which its reader may have converted
		bool flipGreen{ false };	///< the green of its normal maps goes down, as for DirectX and Unreal
	};

	/// The motif of a model, in the conventions of the engine (ADR-0007): left-handed, triangles clockwise.
	///
	/// It computes the missing normals (flat, one per triangle) and the missing tangents (MikkTSpace), removes
	/// the triangles without area, merges the identical vertices, and leaves out the meshes no node shows.
	/// A transform that a position, a rotation and a scale cannot hold goes into a copy of the mesh.
	///
	/// The materials and the images that are shown come with it, compressed: see convertMaterials.
	///
	/// Returns nothing if a number of the model is infinite or not a number, or if an image cannot be read:
	/// report.error then says which.
	[[nodiscard]] std::optional<asset::MotifData> convertModel(const SourceModel& model, const ConvertOptions& options, Report& report);
}
