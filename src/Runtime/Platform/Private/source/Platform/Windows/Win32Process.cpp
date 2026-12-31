#include "Platform/Process.h"

#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

#include "Logging/Logger.h"
#include "Platform/Windows/Win32Text.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace lattice::platform {
	namespace {
		// A HANDLE, closed when it goes.
		class Handle {
		public:
			Handle() = default;
			explicit Handle(HANDLE handle) noexcept : _handle(handle == INVALID_HANDLE_VALUE ? nullptr : handle) {}
			~Handle() { reset(); }
			Handle(Handle&& other) noexcept : _handle(std::exchange(other._handle, nullptr)) {}
			Handle& operator=(Handle&& other) noexcept
			{
				if (this != &other)
				{
					reset();
					_handle = std::exchange(other._handle, nullptr);
				}
				return *this;
			}

			void reset() noexcept
			{
				if (_handle != nullptr)
					CloseHandle(std::exchange(_handle, nullptr));
			}
			[[nodiscard]] HANDLE get() const noexcept { return _handle; }
			[[nodiscard]] explicit operator bool() const noexcept { return _handle != nullptr; }

		private:
			HANDLE _handle = nullptr;
		};

		// Windows gives one text to a program, which cuts it into arguments: this is how to write one so that it comes back the same.
		void addArgument(std::wstring& line, std::wstring_view argument)
		{
			if (!line.empty())
				line += L' ';
			if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring_view::npos)
			{
				line += argument;
				return;
			}
			line += L'"';
			std::size_t backslashes = 0;
			for (const wchar_t c : argument)
			{
				if (c == L'"')
					line.append(backslashes + 1, L'\\');	// doubled before a quote, and one for the quote
				backslashes = c == L'\\' ? backslashes + 1 : 0;
				line += c;
			}
			line.append(backslashes, L'\\');	// the closing quote comes next
			line += L'"';
		}

		// Some programs write UTF-8, others the letters of the console.
		std::string toUtf8Line(std::string line)
		{
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			const int length = static_cast<int>(line.size());
			if (length == 0 || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, line.data(), length, nullptr, 0) > 0)
				return line;
			std::wstring wide(line.size(), L'\0');
			wide.resize(static_cast<std::size_t>(MultiByteToWideChar(CP_OEMCP, 0, line.data(), length, wide.data(), length)));
			return win32::toUtf8(wide);
		}

		class Win32Process final : public Process {
		public:
			Win32Process(Handle job, Handle process, Handle output) noexcept
				: _output(std::move(output)), _process(std::move(process)), _job(std::move(job)) {}

			std::vector<std::string> takeLines() override
			{
				// Asked first: what is in the pipe after that is all there will be.
				const bool isOver = exitCode().has_value();
				std::vector<std::string> lines;
				std::array<char, 4096> buffer;
				DWORD waiting = 0;
				while (PeekNamedPipe(_output.get(), nullptr, 0, nullptr, &waiting, nullptr) && waiting > 0)
				{
					DWORD count = 0;
					if (!ReadFile(_output.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr) || count == 0)
						break;
					for (const char c : std::string_view(buffer.data(), count))
						if (c == '\n')
							lines.push_back(toUtf8Line(std::exchange(_line, {})));
						else
							_line += c;
				}
				if (isOver && !_line.empty())
					lines.push_back(toUtf8Line(std::exchange(_line, {})));
				return lines;
			}

			std::optional<int> exitCode() override
			{
				DWORD code = 0;
				if (WaitForSingleObject(_process.get(), 0) != WAIT_OBJECT_0 || !GetExitCodeProcess(_process.get(), &code))
					return std::nullopt;
				return static_cast<int>(code);
			}

		private:
			std::string _line;	// the beginning of the one that is being written
			Handle _output;
			Handle _process;
			Handle _job;	// closing it stops all that is left in it
		};
	}

	std::unique_ptr<Process> Process::start(const std::filesystem::path& program, const std::vector<std::string>& arguments, const std::filesystem::path& folder)
	{
		const auto fail = [&program](std::string_view what) {
			const DWORD error = GetLastError();		// before anything else changes it
			LATTICE_LOG_ERROR(Core, "Cannot start {}: {}, Windows error {}", win32::toUtf8(program.wstring()), what, error);
			return nullptr;
		};

		// Only what it is given below may be inherited: the end where it writes, and an empty input.
		SECURITY_ATTRIBUTES inherited{ sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
		HANDLE readEnd = nullptr;
		HANDLE writeEnd = nullptr;
		if (!CreatePipe(&readEnd, &writeEnd, &inherited, 0))
			return fail("no pipe");
		Handle output(readEnd);
		const Handle written(writeEnd);
		SetHandleInformation(output.get(), HANDLE_FLAG_INHERIT, 0);
		const Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherited, OPEN_EXISTING, 0, nullptr));

		// Its children go with it: a compiler left alone keeps its files open.
		Handle job(CreateJobObjectW(nullptr, nullptr));
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
		limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		if (!job || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
			return fail("no job");

		std::array<HANDLE, 2> handles{ written.get(), input.get() };
		SIZE_T size = 0;
		InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
		std::vector<std::byte> memory(size);
		const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
		if (!input || !InitializeProcThreadAttributeList(list, 1, 0, &size))
			return fail("no attributes");
		const bool isListed = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(), sizeof(handles), nullptr, nullptr) != FALSE;

		STARTUPINFOEXW startup{};
		startup.StartupInfo.cb = sizeof(startup);
		startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
		startup.StartupInfo.hStdInput = input.get();
		startup.StartupInfo.hStdOutput = written.get();
		startup.StartupInfo.hStdError = written.get();
		startup.lpAttributeList = list;

		std::wstring line;
		addArgument(line, program.wstring());
		for (const std::string& argument : arguments)
			addArgument(line, win32::toWide(argument));

		// Asleep until it is in the job: it could start another one before.
		PROCESS_INFORMATION started{};
		const BOOL isStarted = isListed && CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE,
			CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, folder.empty() ? nullptr : folder.c_str(), &startup.StartupInfo, &started);
		const DWORD error = GetLastError();
		DeleteProcThreadAttributeList(list);
		if (!isStarted)
		{
			SetLastError(error);
			return fail("it was refused");
		}
		Handle process(started.hProcess);
		const Handle thread(started.hThread);
		if (!AssignProcessToJobObject(job.get(), process.get()))
		{
			const DWORD reason = GetLastError();
			TerminateProcess(process.get(), 1);
			SetLastError(reason);
			return fail("it cannot be put in a job");
		}
		ResumeThread(thread.get());
		return std::make_unique<Win32Process>(std::move(job), std::move(process), std::move(output));
	}
}
