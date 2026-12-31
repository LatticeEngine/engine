#pragma once

/// @file
/// CommandRunner: the programs that the editor starts, such as the compiler (ADR-0029, section 10).

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Level.h"

namespace lattice::platform {
	class Process;
}

namespace lattice::editor {
	/// A program to run, and what to give it: see platform::Process::start.
	struct Command {
		std::filesystem::path program;
		std::vector<std::string> arguments;
		std::filesystem::path folder;
	};

	/// Runs commands one after the other, while the editor goes on. What they write goes to the log.
	class CommandRunner {
	public:
		CommandRunner();
		/// Stops what runs.
		~CommandRunner();
		CommandRunner(const CommandRunner&) = delete;
		CommandRunner& operator=(const CommandRunner&) = delete;

		/// Starts them. Each one waits for the one before, and only runs if it returned 0.
		/// @param name for the log: "Build of Sandbox".
		/// @param onDone called by update(): true if all of them returned 0.
		/// @pre Nothing runs.
		void run(std::string name, std::vector<Command> commands, std::function<void(bool)> onDone = {});
		/// Reads what they wrote, and starts the next one. Once per frame.
		void update();
		/// Stops them. onDone is not called.
		void stop();
		[[nodiscard]] bool isRunning() const noexcept { return _process != nullptr; }

		/// The level of a line written by a compiler or CMake: "a.cpp(3,1): error C2065: ..." is an error.
		[[nodiscard]] static logging::Level levelOf(std::string_view line);

	private:
		void startNext();
		void finish(bool isRight);

		std::string _name;
		std::vector<Command> _commands;
		std::size_t _next{ 0 };
		std::function<void(bool)> _onDone;
		std::unique_ptr<platform::Process> _process;	// null when nothing runs
	};
}
