#pragma once

/// @file
/// Process: another program, whose output is read (ADR-0029, section 10).

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lattice::platform {
	/// A program started by this one, without a window: a compiler, CMake.
	class Process {
	public:
		/// Starts it, and does not wait.
		/// @param program its full path.
		/// @param arguments in UTF-8, each one as the program must receive it: they need no quotes.
		/// @param folder its current directory.
		/// @return Null if it cannot be started: the reason is in the log.
		[[nodiscard]] static std::unique_ptr<Process> start(const std::filesystem::path& program, const std::vector<std::string>& arguments,
			const std::filesystem::path& folder);

		/// Stops it if it still runs, with all the programs that it started.
		virtual ~Process() = default;

		Process(const Process&) = delete;
		Process& operator=(const Process&) = delete;

		/// The lines that it wrote since the last call, errors too, in UTF-8. Never waits. Call it often: a program whose output nobody
		/// reads stops to wait.
		[[nodiscard]] virtual std::vector<std::string> takeLines() = 0;
		/// What it returned. Nothing while it runs. Its last lines may still have to be taken.
		[[nodiscard]] virtual std::optional<int> exitCode() = 0;

	protected:
		Process() = default;
	};
}
