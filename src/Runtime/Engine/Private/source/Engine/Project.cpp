#include "Engine/Project.h"

#include <algorithm>
#include <cstddef>
#include <vector>

#include "IO/File.h"
#include "Logging/Logger.h"

namespace lattice::engine {
	namespace {
		std::string_view trim(std::string_view text)
		{
			constexpr std::string_view kSpaces = " \t\r";
			const std::size_t first = text.find_first_not_of(kSpaces);
			if (first == std::string_view::npos)
				return {};
			return text.substr(first, text.find_last_not_of(kSpaces) - first + 1);
		}

		std::filesystem::path pathOf(std::string_view utf8)
		{
			return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
		}

		// Below the folder of the project, wherever it is: neither C:/Assets nor ../Assets.
		bool isInside(const std::filesystem::path& path)
		{
			return !path.empty() && !path.has_root_path() && std::ranges::none_of(path, [](const std::filesystem::path& part) { return part == ".."; });
		}

		// It is given to CMake, and becomes the name of a file: nothing else than the name of a target.
		bool isTarget(std::string_view text)
		{
			return !text.empty() && text.front() != '-' && std::ranges::all_of(text, [](char c) {
				return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
			});
		}
	}

	std::optional<Project> parseProject(std::string_view text, const std::filesystem::path& file)
	{
		const std::string shown = io::toText(file.filename());
		Project project;
		project.file = file;
		project.name = io::toText(file.stem());
		std::filesystem::path assets = "Assets";

		if (text.starts_with("\xEF\xBB\xBF"))
			text.remove_prefix(3);	// Notepad puts it first
		for (std::size_t line = 1; !text.empty(); ++line)
		{
			const std::size_t end = std::min(text.find('\n'), text.size());
			const std::string_view content = trim(text.substr(0, end));
			text.remove_prefix(std::min(end + 1, text.size()));
			if (content.empty() || content.front() == '#')
				continue;

			const std::size_t equal = content.find('=');
			if (equal == std::string_view::npos)
			{
				LATTICE_LOG_ERROR(Core, "{}, line {}: \"name = value\" is expected", shown, line);
				return std::nullopt;
			}
			const std::string_view name = trim(content.substr(0, equal));
			const std::string_view value = trim(content.substr(equal + 1));
			bool isRight = true;
			if (name == "name")
			{
				project.name = value;
				isRight = !value.empty();
			}
			else if (name == "game")
			{
				project.game = value;
				isRight = isTarget(value);
			}
			else if (name == "assets")
			{
				assets = pathOf(value);
				isRight = isInside(assets);
			}
			else if (name == "scene")
			{
				project.scene = pathOf(value);
				isRight = isInside(project.scene);
			}
			else
				LATTICE_LOG_WARN(Core, "{}, line {}: {} is not known", shown, line, name);
			if (!isRight)
			{
				LATTICE_LOG_ERROR(Core, "{}, line {}: \"{}\" cannot be the value of {}", shown, line, value, name);
				return std::nullopt;
			}
		}
		project.assets = file.parent_path() / assets;
		return project;
	}

	std::optional<Project> loadProject(const std::filesystem::path& file)
	{
		const std::optional<std::vector<std::byte>> bytes = io::readFile(file);
		if (!bytes)
		{
			LATTICE_LOG_ERROR(Core, "The project {} cannot be read", io::toText(file));
			return std::nullopt;
		}
		return parseProject({ reinterpret_cast<const char*>(bytes->data()), bytes->size() }, file);
	}
}
