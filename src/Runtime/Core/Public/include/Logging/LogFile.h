#pragma once

/// @file
/// The log files of a program: their names, and how many are kept (ADR-0029, section 11).

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace lattice::logging
{
	/// The name of the log of a run: "lattice_app_2026-12-29_14-43-05.log".
	///
	/// The names of one program, in alphabetical order, are also in the order of time.
	/// @param program The name of the program, without extension, in ASCII.
	/// @param start When the run started. Shown in UTC, as the lines of the log.
	[[nodiscard]] std::string logFileName(std::string_view program, std::chrono::system_clock::time_point start);

	/// Deletes the oldest logs of program in folder, and leaves the keep newest ones.
	///
	/// Other files are never touched, nor the logs of another program. A log that cannot be deleted, such as the one of
	/// a run still going, is left there. Does nothing if the folder does not exist.
	void removeOldLogs(const std::filesystem::path& folder, std::string_view program, std::size_t keep);

	/// How many logs startLogFile leaves in a folder, the new one included.
	inline constexpr std::size_t kKeptLogs = 5;

	/// Writes the log of this run in a file: each message sent to the Logger from now on is also in it.
	///
	/// The folders are tried in order, and created if needed: the file goes into the first one where it can be opened.
	/// The old logs of program there are then removed.
	/// @param folders Where the log can go, the best first. An empty path is skipped.
	/// @param program The name of the program, as for logFileName.
	/// @param start When the run started.
	/// @return The path of the file, or an empty path if no folder accepts it: the Logger is then unchanged.
	std::filesystem::path startLogFile(std::span<const std::filesystem::path> folders, std::string_view program,
		std::chrono::system_clock::time_point start);
}
