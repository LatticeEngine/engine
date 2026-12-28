#pragma once

/// @file
/// Compresses images to the formats the GPU reads without unpacking them (ADR-0026, section 5).

#include "Asset/MotifFile.h"
#include "AssetTool/ImagePreparation.h"
#include "Image/Image.h"

namespace lattice::assettool {
	/// Compresses every level of an image made by prepareImage, on all the cores of the processor.
	///
	/// Normals become BC5, which keeps only red and green: the shader computes blue. The others become BC7, or
	/// BC7 sRGB for an Srgb image, whose errors are then weighed as the eye sees them. The same image always
	/// gives the same bytes, and the same hash. The name is left empty.
	[[nodiscard]] asset::MotifTexture compressImage(const image::Image& image, ImageContent content = ImageContent::Values);
}
