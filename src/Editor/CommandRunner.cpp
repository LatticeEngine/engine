#include "CommandRunner.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "Logging/Logger.h"
#include "Platform/Process.h"

namespace lattice::editor {
	CommandRunner::CommandRunner() = default;
	CommandRunner::~CommandRunner() = default;

	void CommandRunner::run(std::string name, std::vector<Command> commands, std::function<void(bool)> onDone)
	{
		_name = std::move(name);
		_commands = std::move(commands);
		_onDone = std::move(onDone);
		_next = 0;
		LATTICE_LOG_INFO(Core, "{}: started", _name);
		startNext();
	}

	void CommandRunner::startNext()
	{
		if (_next == _commands.size())
		{
			finish(true);
			return;
		}
		const Command& command = _commands[_next++];
		_process = platform::Process::start(command.program, command.arguments, command.folder);
		if (_process == nullptr)
			finish(false);	// the log says why
	}

	void CommandRunner::finish(bool isRight)
	{
		_process.reset();
		if (isRight)
			LATTICE_LOG_INFO(Core, "{}: done", _name);
		else
			LATTICE_LOG_ERROR(Core, "{}: failed", _name);
		// Last, and apart: it can run something else.
		if (const std::function<void(bool)> onDone = std::exchange(_onDone, {}))
			onDone(isRight);
	}

	void CommandRunner::stop()
	{
		_process.reset();
		_onDone = {};
	}

	void CommandRunner::update()
	{
		if (_process == nullptr)
			return;
		const std::optional<int> code = _process->exitCode();	// before its last lines
		for (const std::string& line : _process->takeLines())
			switch (levelOf(line))
			{
			case logging::Level::Error: LATTICE_LOG_ERROR(Core, "{}", line); break;
			case logging::Level::Warn: LATTICE_LOG_WARN(Core, "{}", line); break;
			default: LATTICE_LOG_INFO(Core, "{}", line); break;
			}
		if (!code)
			return;
		if (*code == 0)
			startNext();
		else
			finish(false);
	}

	logging::Level CommandRunner::levelOf(std::string_view line)
	{
		const auto has = [line](std::string_view text) { return line.find(text) != std::string_view::npos; };
		if (has(": error") || has(": fatal error") || line.starts_with("CMake Error") || line.starts_with("CPack Error"))
			return logging::Level::Error;
		if (has(": warning") || line.starts_with("CMake Warning"))
			return logging::Level::Warn;
		return logging::Level::Info;
	}
}
