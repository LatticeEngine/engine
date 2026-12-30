#include "SceneTool/SceneText.h"

#include <cstdint>
#include <format>
#include <string_view>
#include <variant>

namespace lattice::scenetool {
	namespace {
		// Between quotes. A name comes from a file: what would break the line, or the console, is written as \x0a.
		std::string inQuotes(std::string_view text)
		{
			std::string result = "\"";
			for (const char c : text) {
				const auto byte = static_cast<unsigned char>(c);
				if (byte < 0x20 || byte == 0x7F)
					result += std::format("\\x{:02x}", byte);
				else if (c == '"' || c == '\\')
					result += { '\\', c };
				else
					result += c;
			}
			return result + '"';
		}

		std::string show(bool value)
		{
			return value ? "true" : "false";
		}

		std::string show(float value)
		{
			return std::format("{}", value);	// b.
		}

		std::string show(std::int32_t value)
		{
			return std::format("{}", value);
		}

		std::string show(std::uint32_t value)
		{
			return std::format("{}", value);
		}

		std::string show(const math::Vec2& value)
		{
			return std::format("{} {}", value.x, value.y);
		}

		std::string show(const math::Vec3& value)
		{
			return std::format("{} {} {}", value.x, value.y, value.z);
		}

		std::string show(const math::Vec4& value)
		{
			return std::format("{} {} {} {}", value.x, value.y, value.z, value.w);
		}

		std::string show(const math::Quat& value)
		{
			return std::format("{} {} {} {}", value.x, value.y, value.z, value.w);
		}

		std::string show(const std::string& value)
		{
			return inQuotes(value);
		}
	}

	std::string toText(const asset::SceneData& scene)
	{
		std::string text;
		for (const asset::NodeData& node : scene.nodes)
		{
			text += std::format("node {:016x} {}", node.id, inQuotes(node.name));
			if (node.parent != asset::kNoNodeId)
				text += std::format(" in {:016x}", node.parent);
			if (!node.active)
				text += " (inactive)";
			text += "\n";

			for (const asset::ComponentData& component : node.components)
			{
				text += std::format("\t{}\n", component.type);
				for (const asset::FieldData& field : component.fields)
				{
					const std::string value = std::visit([](const auto& content) { return show(content); }, field.value);
					text += std::format("\t\t{}: {}\n", field.name, value);
				}
			}
		}
		return text;
	}
}
