#include "Logging/LogFile.h"

#include <algorithm>
#include <format>
#include <system_error>
#include <vector>
#include <memory>

#include "Logging/Logger.h"
#include "Logging/Sink/FileSink.h"

namespace lattice::logging
{
	namespace {
		// "2026-12-29_14-43-05"
		constexpr std::size_t kDateLength = 19;
		constexpr std::string_view kExtension = ".log";

		// Whether logFileName could have given this name for program. The length is checked too: without it, the logs of
		// "lattice_app" would also be those of "lattice".
		bool isLogOf(const std::filesystem::path& file, std::string_view program)
		{
			// Not string(): it throws if the name has characters that the code page of Windows does not have.
			const std::u8string utf8 = file.filename().u8string();
			const std::string_view name(reinterpret_cast<const char*>(utf8.data()), utf8.size());
			return name.size() == program.size() + 1 + kDateLength + kExtension.size()
				&& name.starts_with(program)
				&& name[program.size()] == '_'
				&& name.ends_with(kExtension);
		}
	}

	std::string logFileName(std::string_view program, std::chrono::system_clock::time_point start)
	{
		// Without the rounding, %S would also write the fractions of a second.
		const auto seconds = std::chrono::floor<std::chrono::seconds>(start);
		// Dashes in the time: Windows refuses ':' in the name of a file.
		return std::format("{}_{:%Y-%m-%d_%H-%M-%S}{}", program, seconds, kExtension);
	}

	void removeOldLogs(const std::filesystem::path& folder, std::string_view program, std::size_t keep)
	{
		std::vector<std::filesystem::path> logs;
		std::error_code error;
		for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(folder, error))
		{
			if (entry.is_regular_file(error) && isLogOf(entry.path(), program))
				logs.push_back(entry.path());
		}

		// The date is in the names, from the year to the second: their alphabetical order is the order of time.
		std::sort(logs.begin(), logs.end());

		if (logs.size() <= keep)
			return;

		const std::size_t excess = logs.size() - keep;
		for (std::size_t i = 0; i < excess; i++)
		{
			// A log still open in another run cannot be deleted: the next ones must be all the same.
			std::filesystem::remove(logs[i], error);
		}
	}

	std::filesystem::path startLogFile(std::span<const std::filesystem::path> folders, std::string_view program, std::chrono::system_clock::time_point start)
	{
		for (const std::filesystem::path& folder : folders)
		{
			if (folder.empty())
				continue;

			std::error_code error;
			std::filesystem::create_directories(folder, error);
			const std::filesystem::path path = folder / logFileName(program, start);
			auto sink = std::make_unique<FileSink>(path);

			if (sink->isOpen())
			{
				Logger::getInstance().addSink(std::move(sink));
				removeOldLogs(folder, program, kKeptLogs);
				return path;
			}
		}

		return {};	// no folder accepts the file
	}
}
