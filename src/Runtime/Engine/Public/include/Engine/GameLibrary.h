#pragma once

/// @file
/// GameLibrary: the DLL of a game, that the editor loads again when it is compiled again (ADR-0029, section 9).

#include <filesystem>
#include <optional>

#include "Platform/DynamicLibrary.h"
#include "Scene/ComponentTypes.h"

namespace lattice::engine {
	/// The code of a game, in a DLL, and the components it adds to the ones of the engine.
	///
	/// The DLL gives its components with one function:
	///
	/// ```cpp
	/// extern "C" __declspec(dllexport) void latticeRegisterComponents(lattice::scene::ComponentTypes& types)
	/// {
	/// 	types.add<Door>("Door");
	/// }
	/// ```
	///
	/// It opens a copy: Windows locks the file of an open DLL, and the compiler could not write the next one.
	///
	/// @warning No component of the game may be left when the DLL is closed or loaded again: its code no longer exists.
	class GameLibrary {
	public:
		/// Loads nothing yet.
		/// @param file the full path of the DLL that the compiler writes.
		/// @param copyFolder the full path of the folder of the copy, made if needed. Not the one of file.
		GameLibrary(std::filesystem::path file, std::filesystem::path copyFolder);
		/// As unload().
		~GameLibrary();

		GameLibrary(const GameLibrary&) = delete;
		GameLibrary& operator=(const GameLibrary&) = delete;

		/// Closes the DLL if it is open, then opens the file as it is now, and adds its components to types(). The code of the DLL runs:
		/// only one that the user trusts.
		/// @return false if it cannot be copied or opened, or has no latticeRegisterComponents: the reason is in the log, and
		/// nothing is loaded.
		bool load();
		/// Closes the DLL and deletes its copy. types() only has the ones of the engine again. Nothing happens if it is not loaded.
		void unload();

		[[nodiscard]] bool isLoaded() const noexcept { return _library.has_value(); }
		/// Whether the file is no longer the one that the last load() found, even if that one could not be opened. False if there is
		/// no file: the compiler deletes it before it writes the next one.
		[[nodiscard]] bool hasChanged() const;

		/// The components of the engine, and the ones of the game while it is loaded.
		[[nodiscard]] const scene::ComponentTypes& types() const noexcept { return _types; }

	private:
		std::filesystem::path _file;
		std::filesystem::path _copy;	// the file that is open
		std::optional<std::filesystem::file_time_type> _loadedTime;		// of _file at the last load(); empty before the first one
		std::optional<platform::DynamicLibrary> _library;
		scene::ComponentTypes _types;	// after _library: destroyed before it
	};
}
