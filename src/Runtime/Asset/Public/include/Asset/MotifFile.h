#pragma once

/// @file
/// The .motif file (ADR-0026, sections 1 and 8): a tree of nodes, and the meshes they show. Written by
/// lattice_asset_tool at build time, read by the AssetManager.
///
/// Layout, little-endian, written field by field like a .shader file:
///
/// | Part    | Fields                                                                                   | Bytes |
/// |---------|------------------------------------------------------------------------------------------|-------|
/// | Header  | magic "LTMO", version (u32), node count (u32), mesh count (u32)                          | 16    |
/// | Nodes   | per node: name, parent (u32), mesh (u32), position (3 floats), rotation (x, y, z, w), scale (3 floats) | 48 each, plus the name |
/// | Meshes  | per mesh: name, part count (u32), then its parts                                         | 4 each, plus the name and the parts |
/// | Parts   | per part: vertex count (u32), index count (u32), then the vertices and the indices (u32) | 8 each, plus 48 per vertex and 4 per index |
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
#include "Renderer/Mesh.h"

namespace lattice::asset {
	/// The first four bytes of every .motif file.
	inline constexpr std::array<char, 4> kMotifFileMagic{ 'L', 'T', 'M', 'O' };

	/// The layout version. Raised at every change of the layout: an older file is refused.
	inline constexpr std::uint32_t kMotifFileVersion = 1;

	/// An index that points to nothing: a node without a parent, or without a mesh. 0 is a real one.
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

	/// What a node shows. It is cut into parts, one per material: the body of a car, its windows...
	struct MotifMesh {
		std::string name;	///< for the messages of the log
		std::vector<renderer::MeshData> parts;
	};

	/// A whole .motif file. The nodes are a list and not a tree, each one knowing its parent: parents come
	/// before their children, so one pass from the first to the last can create them all.
	struct MotifData {
		std::vector<MotifNode> nodes;
		std::vector<MotifMesh> meshes;
	};

	/// Builds the whole .motif file in memory, in the layout above. The indices are written as they are: it
	/// is the reader that refuses the ones that point to nothing.
	[[nodiscard]] std::vector<std::byte> encodeMotifFile(const MotifData& motif);

	/// Reads a .motif file from its bytes. Returns nothing, and logs an error naming sourceName in category
	/// Asset, if the file is not a valid one: wrong magic, another version, cut or too long, a parent that is
	/// not before its child, a mesh or a vertex that does not exist, or indices that do not make whole
	/// triangles. What it returns can be used without checking any index again.
	[[nodiscard]] std::optional<MotifData> decodeMotifFile(std::span<const std::byte> bytes, std::string_view sourceName);
}
