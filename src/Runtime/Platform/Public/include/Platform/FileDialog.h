#pragma once

/// @file
/// The windows of the system that ask the user for a file (ADR-0029, section 8).

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace lattice::platform {
	class Window;

	/// The files that a dialog shows.
	struct FileType {
		std::string name;						///< for the user: "Scenes"
		std::vector<std::string> extensions;	///< without a point: "lscene". The first one is added to a name that has none.
	};

	/// Asks for a file that exists. Waits for the answer: owner cannot be used until then.
	///
	/// @pre Every event of the last pumpEvents() was read: they are forgotten, and the ones that arrive in the meantime are in the next one.
	/// @param title UTF-8.
	/// @param folder where it starts. Empty: where the user was the last time.
	/// @return Nothing if the user changed their mind.
	[[nodiscard]] std::optional<std::filesystem::path> askOpenFile(Window& owner, const std::string& title, const FileType& type, const std::filesystem::path& folder = {});

	/// Asks where to write a file. The user confirms if it already exists. Its extension is added if it is missing.
	/// @pre As askOpenFile().
	/// @param suggested the folder where it starts, and the name to begin with. Can be empty.
	[[nodiscard]] std::optional<std::filesystem::path> askSaveFile(Window& owner, const std::string& title, const FileType& type, const std::filesystem::path& suggested = {});
}
