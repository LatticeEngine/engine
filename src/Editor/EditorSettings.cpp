#include "EditorSettings.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "EditorStyle.h"
#include "IO/File.h"
#include "Logging/Logger.h"

namespace lattice::editor {
	namespace {
		constexpr const char* kTrusted = "Trusted.txt";		// a project per line
		constexpr const char* kScene = "Recovery.lscene";
		constexpr const char* kSceneFile = "Recovery.txt";	// where it comes from

		std::string readText(const std::filesystem::path& file)
		{
			const std::optional<std::vector<std::byte>> bytes = io::readFile(file);
			return bytes ? std::string(reinterpret_cast<const char*>(bytes->data()), bytes->size()) : std::string();
		}

		bool writeText(const std::filesystem::path& file, const std::string& text)
		{
			std::error_code ignored;
			std::filesystem::create_directories(file.parent_path(), ignored);
			return io::replaceFile(file, std::as_bytes(std::span(text)));
		}

		// The same text for the same file, however it was given.
		std::string nameOf(const std::filesystem::path& project)
		{
			std::error_code error;
			const std::filesystem::path full = std::filesystem::weakly_canonical(project, error);
			return textOf(error ? project : full);
		}
	}

	bool EditorSettings::isTrusted(const std::filesystem::path& project) const
	{
		if (_folder.empty())
			return false;
		const std::string text = "\n" + readText(_folder / kTrusted);
		return text.find("\n" + nameOf(project) + "\n") != std::string::npos;
	}

	void EditorSettings::trust(const std::filesystem::path& project)
	{
		if (_folder.empty() || isTrusted(project))
			return;
		if (!writeText(_folder / kTrusted, readText(_folder / kTrusted) + nameOf(project) + "\n"))
			LATTICE_LOG_WARN(Core, "The answer cannot be kept: it will be asked again");
	}

	void EditorSettings::keepScene(const asset::SceneData& scene, const std::filesystem::path& file) const
	{
		if (_folder.empty())
			return;
		// The scene last: without it, there is nothing to find.
		if (!writeText(_folder / kSceneFile, textOf(file)) || !asset::saveSceneFile(_folder / kScene, scene))
			LATTICE_LOG_WARN(Core, "The scene could not be kept: if the game crashes, what is not saved is lost");
	}

	void EditorSettings::forgetScene() const
	{
		if (_folder.empty())
			return;
		std::error_code ignored;
		std::filesystem::remove(_folder / kScene, ignored);
		std::filesystem::remove(_folder / kSceneFile, ignored);
	}

	std::optional<EditorSettings::Recovery> EditorSettings::keptScene() const
	{
		std::error_code ignored;
		if (_folder.empty() || !std::filesystem::exists(_folder / kScene, ignored))
			return std::nullopt;
		std::optional<asset::SceneData> scene = asset::loadSceneFile(_folder / kScene);
		if (!scene)
			return std::nullopt;
		return Recovery{ std::move(*scene), pathOf(readText(_folder / kSceneFile)) };
	}
}
