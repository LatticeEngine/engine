#pragma once

/// @file
/// The .lmotif file (ADR-0026, sections 1 and 8): a tree of nodes, the meshes they show, their materials
/// and their images. Written by lattice_asset_tool at build time, read by the AssetManager.
///
/// Layout, little-endian, written field by field like a .shader file:
///
/// | Part    | Fields                                                                                   | Bytes |
/// |---------|------------------------------------------------------------------------------------------|-------|
/// | Header  | magic "LTMO", version (u32), then the counts of nodes, meshes, materials and textures (u32) | 24 |
/// | Nodes   | per node: name, parent (u32), mesh (u32), position (3 floats), rotation (x, y, z, w), scale (3 floats) | 48 each, plus the name |
/// | Meshes  | per mesh: name, part count (u32), then its parts                                         | 4 each, plus the name and the parts |
/// | Parts   | per part: material (u32), vertex count (u32), index count (u32), then the vertices and the indices (u32) | 12 each, plus 48 per vertex and 4 per index |
/// | Materials | per material: name, baseColor (4 floats), emissive (3 floats), metallic, roughness, then baseColorMap, normalMap, ormMap and emissiveMap (u32), alphaCutoff (float), flags (u32): 1 for twoSided, 2 for masked | 60 each, plus the name |
/// | Textures | per texture: name, hash (u64), format (u32), width (u32), height (u32), level count (u32), then the blocks of each level | 24 each, plus the name and 16 per block |
///
/// A vertex is its position, normal, uv and tangent: 12 floats, in the order of renderer::Vertex.
/// A name is its length in bytes (u16, not counted above), then its characters, without a final zero.

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "RHI/Format.h"
#include "Renderer/Mesh.h"

namespace lattice::asset {
	/// The first four bytes of every .lmotif file.
	inline constexpr std::array<char, 4> kMotifFileMagic{ 'L', 'T', 'M', 'O' };

	/// The layout version. Raised at every change of the layout: an older file is refused.
	inline constexpr std::uint32_t kMotifFileVersion = 4;

	/// An index that points to nothing: a node without a parent or a mesh, a part without a material,
	/// a material without an image. 0 is a real one.
	inline constexpr std::uint32_t kNoIndex = std::numeric_limits<std::uint32_t>::max();

	/// One object of a motif, placed relative to its parent like a Transform.
	struct MotifNode {
		std::string name;
		std::uint32_t parent{ kNoIndex };	///< in MotifData::nodes, always before this one; kNoIndex: at the top
		std::uint32_t mesh{ kNoIndex };		///< in MotifData::meshes; several nodes can show the same one
		math::Vec3 position{ 0.0f, 0.0f, 0.0f };	///< in metres
		math::Quat rotation{};
		math::Vec3 scale{ 1.0f, 1.0f, 1.0f };
	};

	/// The triangles of a mesh that share a material.
	struct MotifPart {
		renderer::MeshData triangles;
		std::uint32_t material{ kNoIndex };	///< in MotifData::materials; kNoIndex: the model gives none
	};

	/// What a node shows. It is cut into parts, one per material: the body of a car, its windows...
	struct MotifMesh {
		std::string name;	///< for the messages of the log
		std::vector<MotifPart> parts;
	};

	/// The values of a material of the Standard surface (ADR-0026, section 6), and its images: indices in
	/// MotifData::textures, kNoIndex for none.
	struct MotifMaterial {
		std::string name;
		math::Vec4 baseColor{ 1.0f, 1.0f, 1.0f, 1.0f };	///< linear
		math::Vec3 emissive{ 0.0f, 0.0f, 0.0f };		///< in cd/m2
		float metallic{ 0.0f };
		float roughness{ 0.5f };
		std::uint32_t baseColorMap{ kNoIndex };
		std::uint32_t normalMap{ kNoIndex };
		std::uint32_t ormMap{ kNoIndex };
		std::uint32_t emissiveMap{ kNoIndex };
		bool twoSided{ false };	///< seen from behind too: renderer::MaterialDesc::twoSided
		bool masked{ false };	///< with holes where the alpha is below alphaCutoff: renderer::MaterialDesc::masked
		float alphaCutoff{ 0.5f };
	};

	/// An image as the GPU stores it: compressed, one byte per pixel instead of four (ADR-0026, section 5).
	struct MotifTexture {
		std::string name;			///< for the messages of the log
		std::uint64_t hash{ 0 };	///< of its contents: two textures with the same one are the same image
		rhi::Format format{ rhi::Format::Unknown };	///< BC5Unorm, BC7Unorm or BC7UnormSrgb
		std::uint32_t width{ 0 };	///< of level 0, in pixels: a multiple of 4
		std::uint32_t height{ 0 };	///< of level 0, in pixels: a multiple of 4
		/// The blocks of each level, rows from top to bottom with nothing between them. A block holds 4 x 4 pixels
		/// in 16 bytes; a level smaller than one takes a whole one.
		std::vector<std::vector<std::byte>> levels;
	};

	/// A whole .lmotif file. The nodes are a list and not a tree, each one knowing its parent: parents come
	/// before their children, so one pass from the first to the last can create them all.
	struct MotifData {
		std::vector<MotifNode> nodes;
		std::vector<MotifMesh> meshes;
		std::vector<MotifMaterial> materials;
		std::vector<MotifTexture> textures;
	};

	/// Builds the whole .lmotif file in memory, in the layout above. The indices are written as they are: it
	/// is the reader that refuses the ones that point to nothing.
	[[nodiscard]] std::vector<std::byte> encodeMotifFile(const MotifData& motif);

	/// Reads a .lmotif file from its bytes. Returns nothing, and logs an error naming sourceName in category
	/// Asset, if the file is not a valid one: wrong magic, another version, cut or too long, a parent that is
	/// not before its child, a mesh, a vertex, a material or a texture that does not exist, indices that
	/// do not make whole triangles, or a texture the GPU would refuse. What it returns can be used without checking any index again.
	[[nodiscard]] std::optional<MotifData> decodeMotifFile(std::span<const std::byte> bytes, std::string_view sourceName);
}
