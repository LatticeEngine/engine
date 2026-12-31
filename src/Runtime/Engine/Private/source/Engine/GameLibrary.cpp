#include "Engine/GameLibrary.h"

#include <system_error>
#include <utility>

#include "Engine/Game.h"
#include "Logging/Logger.h"
#include "Renderer/RegisterComponents.h"

namespace lattice::engine {
	namespace {
		/// The components of the engine alone.
		scene::ComponentTypes engineTypes()
		{
			scene::ComponentTypes types;
			scene::registerComponents(types);
			renderer::registerComponents(types);
			return types;
		}
	}

	GameLibrary::GameLibrary(std::filesystem::path file, std::filesystem::path copyFolder)
		: _file(std::move(file)), _copy(std::move(copyFolder) / _file.filename()), _types(engineTypes())
	{
	}

	GameLibrary::~GameLibrary()
	{
		unload();
	}

	bool GameLibrary::load()
	{
		if (isLoaded())
		{
			unload();		// Windows locks the old copy while it is open
		}

		std::error_code error;
		const auto time = std::filesystem::last_write_time(_file, error);
		if (error)		// there is no file
			_loadedTime.reset();
		else
			_loadedTime = time;

		std::filesystem::path directory = _copy.parent_path();
		std::filesystem::create_directories(directory, error);

		std::filesystem::copy(_file, _copy, std::filesystem::copy_options::overwrite_existing, error);
		if (error)
		{
			LATTICE_LOG_ERROR(Core, "GameLibrary: the DLL of the game could not be copied");
			return false;
		}

		_library = platform::DynamicLibrary::load(_copy);
		if (!isLoaded())
			return false;

		auto* registerComponents = _library->function<void(scene::ComponentTypes&)>("latticeRegisterComponents");
		if (!registerComponents)
		{
			unload();
			LATTICE_LOG_ERROR(Core, "GameLibrary: this DLL is not a game, it has no latticeRegisterComponents");
			return false;
		}
		const auto* const build = _library->function<std::uint64_t()>("latticeBuild");
		if (build == nullptr || build() != kBuild)
		{
			unload();
			LATTICE_LOG_ERROR(Core, "GameLibrary: the game was not compiled with this engine. Compile both again, in the same configuration");
			return false;
		}
		registerComponents(_types);

		return true;
	}

	void GameLibrary::unload()
	{
		if (!isLoaded())
			return;

		_types = engineTypes();
		_library.reset();

		std::error_code ignored;
		std::filesystem::remove(_copy, ignored);		// the next load() replaces it if it is still there
	}

	bool GameLibrary::hasChanged() const
	{
		std::error_code error;
		const auto time = std::filesystem::last_write_time(_file, error);
		if (error)		// there is no file
			return false;

		return time != _loadedTime;		// always true before the first load()
	}
}
