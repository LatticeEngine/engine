#pragma once

/// @file
/// Makes an image ready to be compressed: its size, its mipmaps, its normals (ADR-0026, section 5).

#include <cstdint>
#include <optional>

#include "Image/Image.h"

namespace lattice::assettool {
	/// What the pixels of an image hold, besides Image::colorSpace.
	enum class ImageContent {
		Values = 0,	///< colours, or data whose channels have nothing to do with each other
		Normals		///< a direction in red, green and blue, from -1 to 1
	};

	struct PrepareOptions {
		ImageContent content{ ImageContent::Values };
		/// Of a masked material: pixels whose alpha is below it are holes. Nothing for the others.
		std::optional<float> alphaCutoff;
	};

	/// Gives source, an image of one level, every mipmap down to 1 x 1.
	///
	/// - Its width and its height become the closest multiples of 4, which D3D12 asks of a compressed texture.
	/// - Normals have a length of 1 at every level: their average is shorter.
	/// - With an alphaCutoff, the same part of the pixels stays visible at each level as in the image, as
	///   near as the alphas of the level allow: the average of leaves and holes is often below the cutoff, and trees would lose
	///   their leaves in the distance.
	[[nodiscard]] image::Image prepareImage(image::Image source, const PrepareOptions& options = {});

	/// The same image with one level of width x height pixels, each between the four closest ones of the first
	/// level of source. To make an image larger, or a little smaller: from half its size, pixels would be missed.
	[[nodiscard]] image::Image resizeImage(const image::Image& source, std::uint32_t width, std::uint32_t height);

	/// Whether prepareImage changes the size of an image: its author would rather know.
	[[nodiscard]] bool needsResize(const image::Image& image) noexcept;
}
