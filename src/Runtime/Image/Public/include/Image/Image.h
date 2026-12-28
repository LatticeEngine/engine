#pragma once

/// @file
/// Image: pixels in CPU memory, with their mipmaps (ADR-0020, section 6).

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace lattice::image {
	/// What the numbers of an image mean.
	enum class ColorSpace : std::uint8_t {
		Srgb = 0,	///< colours, as image editors save them: what the player sees
		Linear = 1	///< data, used as it is: normals, roughness, masks
	};

	/// An image of 4 x 8 bits per pixel: red, green, blue, alpha.
	struct Image {
		std::uint32_t width{ 0 };		///< of level 0, in pixels
		std::uint32_t height{ 0 };		///< of level 0, in pixels
		ColorSpace colorSpace{ ColorSpace::Srgb };	///< of red, green and blue; alpha is always linear
		/// The pixels of each level, 4 bytes each, rows from top to bottom with nothing between them.
		/// Level 0 is the full image; each next one (a mipmap) is half as wide and half as high.
		std::vector<std::vector<std::byte>> levels;

		/// The width of a level, never less than 1 pixel.
		[[nodiscard]] std::uint32_t levelWidth(std::size_t level) const noexcept { return std::max(1u, width >> level); }
		/// The height of a level, never less than 1 pixel.
		[[nodiscard]] std::uint32_t levelHeight(std::size_t level) const noexcept { return std::max(1u, height >> level); }
	};

	/// Reads a PNG, JPEG, TGA or BMP file into an image of one level, whatever the number of channels
	/// and bits in the file. For the game's own files, not for files received from the network: the
	/// decoder is not hardened against malicious ones.
	/// @param colorSpace What the file holds; nothing in it says so reliably.
	/// @return Nothing if it fails; the reason is in the log, in category Core.
	[[nodiscard]] std::optional<Image> loadImage(const std::filesystem::path& path, ColorSpace colorSpace);

	/// The same from the bytes of such a file, already in memory. name is for the log.
	[[nodiscard]] std::optional<Image> decodeImage(std::span<const std::byte> file, std::string_view name, ColorSpace colorSpace);

	/// Makes every level below the first, down to 1 x 1, from level 0. Those the image had are
	/// replaced. Each pixel is the average of the ones it covers in the level above, computed on linear
	/// values for an Srgb image: averaging sRGB values would darken it.
	/// @pre level 0 exists and holds width x height pixels.
	void generateMips(Image& image);
}
