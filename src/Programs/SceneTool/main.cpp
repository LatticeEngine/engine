/// @file
/// lattice_scene_tool (ADR-0029, section 5): prints a .lscene file as text.
///
///     lattice_scene_tool <file.lscene>
///
/// Or the files that it needs, one per line, for the package of a game (section 10):
///
///     lattice_scene_tool --assets <folder of the assets> <path of the scene in it>
///
/// Git can call it to show what changed in a scene. In the repository, a line of .gitattributes:
///
///     *.lscene diff=lscene
///
/// then once on each computer:
///
///     git config diff.lscene.textconv <path of lattice_scene_tool.exe>
///
/// Errors go to stderr, and the exit code is then 1.

#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Asset/SceneFile.h"
#include "Logging/Logger.h"
#include "Logging/Sink/Sink.h"
#include "SceneTool/SceneAssets.h"
#include "SceneTool/SceneText.h"

namespace {
	/// What the engine says of the file. Not on the standard output, which Git reads.
	class ErrorSink final : public lattice::logging::Sink {
	public:
		void write(lattice::logging::Level, lattice::logging::Category, std::string_view message, std::string_view) override
		{
			std::fprintf(stderr, "lattice_scene_tool: %.*s\n", static_cast<int>(message.size()), message.data());
		}
	};

	int run(const std::filesystem::path& path)
	{
		const std::optional<lattice::asset::SceneData> scene = lattice::asset::loadSceneFile(path);
		if (!scene)
			return 1;	// logged
		const std::string text = lattice::scenetool::toText(*scene);
		return std::fwrite(text.data(), 1, text.size(), stdout) == text.size() ? 0 : 1;
	}

	int list(const std::filesystem::path& assets, const std::filesystem::path& scene)
	{
		const std::optional<std::vector<std::string>> files = lattice::scenetool::assetsOf(scene, assets);
		if (!files)
			return 1;	// logged
		for (const std::string& file : *files)
			std::printf("%s\n", file.c_str());
		return 0;
	}
}

int main(int argc, char** argv)
{
	const bool isList = argc == 4 && std::string_view(argv[1]) == "--assets";
	if (argc != 2 && !isList) {
		std::fprintf(stderr, "usage: lattice_scene_tool <file.lscene>\n       lattice_scene_tool --assets <folder> <scene>\n");
		return 1;
	}
	lattice::Logger::getInstance().clearSinks();
	lattice::Logger::getInstance().addSink(std::make_unique<ErrorSink>());
	try {
		return isList ? list(argv[2], argv[3]) : run(argv[1]);
	} catch (const std::exception& exception) {	// no memory left, a path the system refuses...
		std::fprintf(stderr, "lattice_scene_tool: %s\n", exception.what());
		return 1;
	}
}
