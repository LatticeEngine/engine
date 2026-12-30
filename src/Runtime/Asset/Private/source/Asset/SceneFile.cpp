#include "Asset/SceneFile.h"

#include <unordered_set>

#include "Asset/FieldBytes.h"
#include "IO/ByteReader.h"
#include "IO/ByteWriter.h"
#include "IO/File.h"
#include "Logging/Logger.h"

namespace lattice::asset {
	namespace {
		void writeField(io::ByteWriter& out, const FieldData& field)
		{
			out.writeName(field.name);
			writeValue(out, field.value);
		}

		void writeComponent(io::ByteWriter& out, const ComponentData& component)
		{
			out.writeName(component.type);
			out.writeU32(static_cast<std::uint32_t>(component.fields.size()));
			for (const auto& field : component.fields)
				writeField(out, field);
		}

		void writeNode(io::ByteWriter& out, const NodeData& node)
		{
			out.writeU64(node.id);
			out.writeU64(node.parent);
			out.writeName(node.name);
			out.writeU8(node.active);
			out.writeU32(static_cast<std::uint32_t>(node.components.size()));

			for (const auto& component : node.components)
				writeComponent(out, component);
		}

		std::optional<FieldData> readField(io::ByteReader& in)
		{
			std::string name = in.readName();
			std::optional<scene::FieldValue> value = readValue(in);

			if (!value)
				return std::nullopt;
			
			return FieldData({ name, *value });
		}

		// false if the file is cut.
		bool readComponent(io::ByteReader& in, ComponentData& component)
		{
			component.type = in.readName();
			const std::uint32_t count = in.readU32();
			for (std::uint32_t i = 0; i < count; ++i)
			{
				std::optional<FieldData> field = readField(in);

				if (in.isPastEnd())		// the file is cut
					return false;

				if (field)
					component.fields.push_back(*field);
			}
			return !in.isPastEnd();
		}

		std::string_view readNode(io::ByteReader& in, NodeData& node)
		{
			node.id = in.readU64();
			node.parent = in.readU64();
			node.name = in.readName();
			const std::uint8_t active = in.readU8();
			const std::uint32_t count = in.readU32();

			if (in.isPastEnd())
				return "ends in the middle";

			if (active > 1)
				return "is neither active nor inactive";

			node.active = active == 1;
			for (std::uint32_t i = 0; i < count; i++)
			{
				ComponentData component;
				if (!readComponent(in, component))
					return "ends in the middle";

				node.components.push_back(component);
			}

			return "";
		}

		std::string_view checkNode(const NodeData& node, std::unordered_set<std::uint64_t>& ids)
		{
			if (node.id == kNoNodeId)
				return "has no id";

			if (node.parent != kNoNodeId && ids.find(node.parent) == ids.end())
				return "has a parent that is not before it";
			
			if (ids.find(node.id) != ids.end())
				return "has the id of another node";

			ids.insert(node.id);
			return "";
		}
	}

	std::vector<std::byte> encodeSceneFile(const SceneData& scene)
	{
		io::ByteWriter out;
		for (const char letter : kSceneFileMagic)
			out.writeU8(static_cast<std::uint8_t>(letter));
		out.writeU32(kSceneFileVersion);
		out.writeU32(static_cast<std::uint32_t>(scene.nodes.size()));
		for (const NodeData& node : scene.nodes)
			writeNode(out, node);
		return out.take();
	}

	std::optional<SceneData> decodeSceneFile(std::span<const std::byte> bytes, std::string_view sourceName)
	{
		io::ByteReader in(bytes);
		for (const char letter : kSceneFileMagic)
		{
			if (in.readU8() != static_cast<std::uint8_t>(letter))
			{
				LATTICE_LOG_ERROR(Asset, "{} is not a scene file: its magic is not LTSC", sourceName);
				return std::nullopt;
			}
		}

		const std::uint32_t version = in.readU32();
		const std::uint32_t count = in.readU32();
		if (in.isPastEnd()) 
		{
			LATTICE_LOG_ERROR(Asset, "Scene file {} ends in the middle of its header", sourceName);
			return std::nullopt;
		}

		if (version != kSceneFileVersion)
		{
			LATTICE_LOG_ERROR(Asset, "Scene file {} has version {}, the engine reads version {}", sourceName, version, kSceneFileVersion);
			return std::nullopt;
		}

		SceneData scene;
		std::unordered_set<std::uint64_t> ids;
		for (std::uint32_t i = 0; i < count; i++)
		{
			NodeData node;
			std::string_view problem = readNode(in, node);

			if (problem.empty())
				problem = checkNode(node, ids);

			if (problem != "")
			{
				LATTICE_LOG_ERROR(Asset, "Scene file {}: node {} ({}) {}", sourceName, i, node.name, problem);
				return std::nullopt;
			}

			scene.nodes.push_back(node);
		}

		if (in.remaining() > 0)
		{
			LATTICE_LOG_ERROR(Asset, "Scene file {} has {} bytes after its end", sourceName, in.remaining());
			return std::nullopt;
		}

		return scene;
	}

	bool saveSceneFile(const std::filesystem::path& path, const SceneData& scene)
	{
		if (io::replaceFile(path, encodeSceneFile(scene)))
			return true;
		LATTICE_LOG_ERROR(Asset, "Could not write the scene {}", io::toText(path));
		return false;
	}

	std::optional<SceneData> loadSceneFile(const std::filesystem::path& path)
	{
		const std::optional<std::vector<std::byte>> bytes = io::readFile(path);
		if (!bytes)
		{
			LATTICE_LOG_ERROR(Asset, "Could not read the scene {}", io::toText(path));
			return std::nullopt;
		}
		return decodeSceneFile(*bytes, io::toText(path));	// it says what is wrong
	}
}
