#pragma once

/// @file
/// The .lscene file (ADR-0029, section 5): the nodes of a scene, their components and the values of their fields.
///
/// Layout, little-endian, written field by field:
///
/// | Part       | Fields                                                                                     | Bytes |
/// |------------|--------------------------------------------------------------------------------------------|-------|
/// | Header     | magic "LTSC", version (u32), node count (u32)                                              | 12    |
/// | Nodes      | per node: id (u64), parent (u64), name, active (u8: 0 or 1), component count (u32), then its components | 21 each, plus the name and the components |
/// | Components | per component: name of its type, field count (u32), then its fields                        | 4 each, plus the name and the fields |
/// | Fields     | per field: name, then the value as in FieldBytes.h                                         | 5 each, plus the name and the value |
///
/// A name is its length in bytes (u16, not counted above), then its characters, without a final zero.

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Scene/Fields.h"

namespace lattice::asset {
	/// The first four bytes of every .lscene file.
	inline constexpr std::array<char, 4> kSceneFileMagic{ 'L', 'T', 'S', 'C' };

	/// The layout version. Raised at every change of the layout. A new field or a new component does not change it.
	inline constexpr std::uint32_t kSceneFileVersion = 1;

	/// The id of no node: the parent of a node at the top of the scene.
	inline constexpr std::uint64_t kNoNodeId = 0;

	/// One value of a component: "intensity", 800.
	struct FieldData {
		std::string name;
		scene::FieldValue value;

		bool operator==(const FieldData&) const = default;
	};

	/// One component. Its type may be unknown to the program: only its name is there.
	struct ComponentData {
		std::string type;	///< as in scene::ComponentTypes
		std::vector<FieldData> fields;

		bool operator==(const ComponentData&) const = default;
	};

	/// One node.
	struct NodeData {
		std::uint64_t id{ kNoNodeId };		///< its own, never kNoNodeId
		std::uint64_t parent{ kNoNodeId };	///< the id of a node before this one, or kNoNodeId
		std::string name;
		bool active{ true };
		std::vector<ComponentData> components;	///< in the order they were added

		bool operator==(const NodeData&) const = default;
	};

	/// What a .lscene file holds. The nodes are a list and not a tree: parents come before their children. The root of the scene
	/// is not in it.
	struct SceneData {
		std::vector<NodeData> nodes;

		bool operator==(const SceneData&) const = default;
	};

	/// Builds the whole .lscene file in memory, in the layout above.
	/// @pre No name is longer than 65535 bytes.
	[[nodiscard]] std::vector<std::byte> encodeSceneFile(const SceneData& scene);

	/// Reads a .lscene file from its bytes. Returns nothing, and logs an error naming sourceName in category Asset, if the file is
	/// not a valid one: wrong magic, another version, cut or too long, an id that is kNoNodeId or used twice, a parent that is not
	/// before its child, an active that is neither 0 nor 1.
	///
	/// A field whose value cannot be used, as one of a type added later, is left out: see readValue.
	[[nodiscard]] std::optional<SceneData> decodeSceneFile(std::span<const std::byte> bytes, std::string_view sourceName);

	/// Writes a .lscene file, as io::replaceFile: the scene that was there is replaced by a whole one or not at all.
	/// @return false, and logs an error naming the file in category Asset, if it could not.
	[[nodiscard]] bool saveSceneFile(const std::filesystem::path& path, const SceneData& scene);

	/// Reads a .lscene file. Returns nothing, and logs one error naming the file in category Asset, if it cannot be read or is
	/// not a valid one.
	[[nodiscard]] std::optional<SceneData> loadSceneFile(const std::filesystem::path& path);
}
