#pragma once

/// @file
/// Turns the materials of a model and their images into the ones of a motif (ADR-0026, sections 5 and 6).

#include <string>

#include "Asset/MotifFile.h"
#include "AssetTool/SourceModel.h"

namespace lattice::assettool {
	/// Adds to motif the materials its parts use, and their images. Before the call, MotifPart::material is an
	/// index in model.materials; after it, one in motif.materials. What no part uses is left out.
	///
	/// The occlusion, the roughness and the metal go into one image, the ormMap of the Standard surface. The scale
	/// of a normal map and the strength of an occlusion go into their pixels. An image used the same way by
	/// several materials is only written once.
	///
	/// flipGreen turns the green of the normal maps upside down: the engine wants it up, as glTF does, but maps
	/// made for DirectX or Unreal have it down.
	///
	/// Returns false if an image cannot be read, or a value is infinite or not a number: report.error then says
	/// which.
	[[nodiscard]] bool convertMaterials(const SourceModel& model, bool flipGreen, asset::MotifData& motif, Report& report);

	/// name, cut if it is too long for a .lmotif file, which writes its length on 16 bits.
	[[nodiscard]] std::string shorten(const std::string& name);
}
