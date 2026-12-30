#pragma once

/// @file
/// The .lmaterial file (ADR-0029, section 4): a surface, its values and its images.
///
/// Layout, little-endian, written field by field:
///
/// | Part     | Fields                                                                            | Bytes |
/// |----------|-----------------------------------------------------------------------------------|-------|
/// | Header   | magic "LTMA", version (u32)                                                       | 8     |
/// | Settings | name of the surface, twoSided (u8: 0 or 1), masked (u8: 0 or 1), alphaCutoff (f32) | 6, plus the name |
/// | Values   | how many (u32), then each one: see writeField                                     | 4, plus the values |
/// | Images   | how many (u32), then for each: name, path, isColor (u8: 0 or 1)                   | 4, plus 1 each and its two names |
///
/// A name is its length in bytes (u16, not counted above), then its characters, without a final zero. A path is written in the
/// same way.

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Asset/FieldBytes.h"

namespace lattice::asset {
	/// The first four bytes of every .lmaterial file.
	inline constexpr std::array<char, 4> kMaterialFileMagic{ 'L', 'T', 'M', 'A' };

	/// The layout version. Raised at every change of the layout. A new value or a new image does not change it.
	inline constexpr std::uint32_t kMaterialFileVersion = 1;

	/// An image that a material reads.
	struct MaterialImage {
		std::string name;	///< the one of the texture in the HLSL: "baseColorMap"
		std::string path;	///< in the folder of the assets: "Crate.png"
		/// Whether it holds colours, as baseColorMap, or numbers, as normalMap: a file does not say it.
		bool isColor{ false };

		bool operator==(const MaterialImage&) const = default;
	};

	/// What a .lmaterial file holds. The values and the images are known by their name in the HLSL: nothing here says that the
	/// surface has them.
	struct MaterialData {
		std::string surface{ "Standard" };	///< renderer::MaterialDesc::surface
		bool twoSided{ false };				///< renderer::MaterialDesc::twoSided
		bool masked{ false };				///< renderer::MaterialDesc::masked
		float alphaCutoff{ 0.5f };			///< renderer::Material::setAlphaCutoff
		std::vector<FieldData> values;		///< "roughness", 0.7
		std::vector<MaterialImage> images;

		bool operator==(const MaterialData&) const = default;
	};

	/// Builds the whole .lmaterial file in memory, in the layout above.
	/// @pre No name and no path is longer than 65535 bytes.
	[[nodiscard]] std::vector<std::byte> encodeMaterialFile(const MaterialData& material);

	/// Reads a .lmaterial file from its bytes. Returns nothing, and logs an error naming sourceName in category Asset, if the file
	/// is not a valid one: wrong magic, another version, cut or too long, no surface, a bool that is neither 0 nor 1.
	///
	/// A value that cannot be used, as one of a type added later, is left out: see readValue. The numbers are not checked, a float
	/// can be infinite.
	[[nodiscard]] std::optional<MaterialData> decodeMaterialFile(std::span<const std::byte> bytes, std::string_view sourceName);

	/// Writes a .lmaterial file, as io::replaceFile.
	/// @return false, and logs an error naming the file in category Asset, if it could not.
	[[nodiscard]] bool saveMaterialFile(const std::filesystem::path& path, const MaterialData& material);

	/// Reads a .lmaterial file. Returns nothing, and logs one error naming the file in category Asset, if it cannot be read or is
	/// not a valid one.
	[[nodiscard]] std::optional<MaterialData> loadMaterialFile(const std::filesystem::path& path);
}
