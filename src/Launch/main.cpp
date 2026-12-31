#include <atomic>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include "Asset/AssetManager.h"
#include "Asset/SceneConversion.h"
#include "Asset/SceneFile.h"
#include "Engine/Application.h"
#include "Engine/Project.h"
#include "Logging/Logger.h"
#include "Logging/Sink/Sink.h"
#include "Platform/Platform.h"
#include "RHI/Backend.h"
#include "Renderer/RegisterComponents.h"
#include "Renderer/Renderer.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Scene.h"

// The program of a game, for its players (ADR-0029, section 10). lattice_add_game compiles it with the code of the game, and gives
// LATTICE_GAME_PROJECT, the name of the project file next to it.
//
//     Game [-d3d12 | -vulkan] [-check]
//
// -check: draws for a moment, then stops, and returns 1 if something went wrong. Before the package is given to anyone.

extern "C" void latticeRegisterComponents(lattice::scene::ComponentTypes& types);	// LATTICE_GAME, in the game

namespace {
	std::atomic<int> errorCount{ 0 };

	class ErrorCounter final : public lattice::logging::Sink {
	public:
		void write(lattice::logging::Level level, lattice::logging::Category, std::string_view, std::string_view) override
		{
			if (level >= lattice::logging::Level::Error)
				++errorCount;
		}
	};

	class Game final : public lattice::engine::Application {
	public:
		Game(const lattice::engine::ApplicationDesc& desc, std::filesystem::path scene, bool isCheck) : Application(desc), _scene(std::move(scene)), _isCheck(isCheck) {}

	protected:
		void onStartup() override
		{
			lattice::scene::ComponentTypes types;
			lattice::scene::registerComponents(types);
			lattice::renderer::registerComponents(types);
			latticeRegisterComponents(types);
			const std::optional<lattice::asset::SceneData> data = lattice::asset::loadSceneFile(assets().folder() / _scene);
			if (!data)
			{
				requestQuit();	// logged
				return;
			}
			lattice::asset::buildScene(*data, scene(), types);
		}

		void onRender(float) override
		{
			constexpr int kCheckedFrames = 60;
			if (!_isCheck || ++_frames < kCheckedFrames)
				return;
			if (renderer().stats().draws == 0)
				LATTICE_LOG_ERROR(Core, "The scene draws nothing");
			requestQuit();
		}

	private:
		std::filesystem::path _scene;
		bool _isCheck;
		int _frames = 0;
	};
}

int main(int argc, char** argv)
{
	lattice::Logger::getInstance().addSink(std::make_unique<ErrorCounter>());
	const std::span<const char* const> arguments(argv, static_cast<std::size_t>(argc));
	bool isCheck = false;
	for (const char* const argument : arguments)
		isCheck = isCheck || std::string_view(argument) == "-check";

	const std::optional<lattice::engine::Project> project = lattice::engine::loadProject(lattice::platform::executableDirectory() / LATTICE_GAME_PROJECT);
	if (!project)
		return 1;	// logged

	lattice::engine::ApplicationDesc desc;
	desc.logName = LATTICE_GAME_NAME;
	desc.window.title = project->name;
	if (const auto backend = lattice::rhi::parseBackend(arguments))
		desc.backend = *backend;
	int result = 0;
	{
		Game game(desc, project->scene, isCheck);
		result = game.run();
	}
	return isCheck && errorCount > 0 ? 1 : result;
}
