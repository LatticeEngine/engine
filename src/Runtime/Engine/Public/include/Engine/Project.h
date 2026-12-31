#pragma once

/// @file
/// Project: what a .lattice file says of a game (ADR-0029, section 10).

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace lattice::engine {
	/// A game, as its .lattice file describes it. A text file, made to be written by hand:
	///
	/// ```
	/// # Lines that start with # are ignored.
	/// name = Sandbox
	/// game = lattice_sandbox
	/// assets = Assets
	/// scene = Demo.lscene
	/// ```
	struct Project {
		std::filesystem::path file;		///< The .lattice file.
		std::string name;				///< Shown to the user. If the file has none: the name of the file.
		std::string game;				///< The CMake target given to lattice_add_game. Empty without code.
		std::filesystem::path assets;	///< The full path of the folder of its assets, where its scenes are saved.
		std::filesystem::path scene;	///< The first scene, in assets. Empty if there is none.

		/// The target of the DLL that the editor loads, and its name.
		[[nodiscard]] std::string library() const { return game + "_game"; }
		/// The target of the zip for the players.
		[[nodiscard]] std::string package() const { return game + "_package"; }
	};

	/// Reads a .lattice file.
	/// @return Nothing if it cannot be read, or if a value is not one: the reason is in the log. A name that is not known is a warning.
	[[nodiscard]] std::optional<Project> loadProject(const std::filesystem::path& file);

	/// The same, from the text of the file. assets is below the folder of file.
	[[nodiscard]] std::optional<Project> parseProject(std::string_view text, const std::filesystem::path& file);
}
