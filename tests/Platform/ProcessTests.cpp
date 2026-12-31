#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "Platform/Process.h"

// ADR-0029, section 10: a program started by the editor. Here, the console of Windows and CMake.

namespace {
	using lattice::platform::Process;

	std::filesystem::path console()
	{
		char* root = nullptr;
		std::size_t size = 0;
		_dupenv_s(&root, &size, "SystemRoot");
		const std::filesystem::path folder = root != nullptr ? root : "C:/Windows";
		std::free(root);
		return folder / "System32" / "cmd.exe";
	}

	struct Result {
		std::vector<std::string> lines;
		int code = -1;
	};

	// Waits for the end, 30 seconds at most.
	Result finish(Process& process)
	{
		Result result;
		const auto start = std::chrono::steady_clock::now();
		while (std::chrono::steady_clock::now() - start < std::chrono::seconds(30))
		{
			const std::optional<int> code = process.exitCode();
			const std::vector<std::string> lines = process.takeLines();
			result.lines.insert(result.lines.end(), lines.begin(), lines.end());
			if (code)
			{
				result.code = *code;
				return result;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		ADD_FAILURE() << "it does not stop";
		return result;
	}
}

TEST(PlatformProcess, GivesItsLinesAndWhatItReturns)
{
	const std::unique_ptr<Process> process = Process::start(console(), { "/c", "echo one& echo two>&2& exit 3" }, testing::TempDir());
	ASSERT_NE(process, nullptr);
	const Result result = finish(*process);
	EXPECT_EQ(result.code, 3);
	EXPECT_EQ(result.lines, (std::vector<std::string>{ "one", "two" }));
}

TEST(PlatformProcess, RunsInItsFolder)
{
	const std::filesystem::path folder = std::filesystem::path(testing::TempDir()) / "lattice process";
	std::filesystem::create_directories(folder);
	const std::unique_ptr<Process> process = Process::start(console(), { "/c", "cd" }, folder);
	ASSERT_NE(process, nullptr);
	const Result result = finish(*process);
	ASSERT_EQ(result.lines.size(), 1u);
	EXPECT_TRUE(std::filesystem::equivalent(result.lines[0], folder));
}

// CMake writes its argument back.
TEST(PlatformProcess, TheArgumentsArriveAsTheyAre)
{
	const std::vector<std::string> arguments{ "plain", "two words", "a \"quote\"", "C:\\folder with space\\", "back\\\\\"slash", "caf\xC3\xA9" };
	for (const std::string& argument : arguments)
	{
		const std::unique_ptr<Process> process = Process::start(LATTICE_CMAKE, { "-E", "echo", argument }, {});
		ASSERT_NE(process, nullptr);
		const Result result = finish(*process);
		EXPECT_EQ(result.code, 0);
		EXPECT_EQ(result.lines, std::vector<std::string>{ argument });
	}
}

// More than the pipe can hold: it waits for us, and nothing is lost.
TEST(PlatformProcess, ALongOutputIsWhole)
{
	const std::unique_ptr<Process> process = Process::start(console(), { "/c", "for /L %i in (1,1,3000) do @echo line %i of a long output" }, testing::TempDir());
	ASSERT_NE(process, nullptr);
	const Result result = finish(*process);
	ASSERT_EQ(result.lines.size(), 3000u);
	EXPECT_EQ(result.lines.front(), "line 1 of a long output");
	EXPECT_EQ(result.lines.back(), "line 3000 of a long output");
}

TEST(PlatformProcess, IsStoppedWithTheObject)
{
	// ping waits a second between two calls: it is a child of the console, and holds the file.
	const std::filesystem::path file = std::filesystem::path(testing::TempDir()) / "lattice_process.txt";		// cmd does not read \" as the others do: no spaces
	std::unique_ptr<Process> process = Process::start(console(), { "/c", "ping -n 60 127.0.0.1 > lattice_process.txt" }, testing::TempDir());
	ASSERT_NE(process, nullptr);
	const auto start = std::chrono::steady_clock::now();
	while (!std::filesystem::exists(file) && std::chrono::steady_clock::now() - start < std::chrono::seconds(10))
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	EXPECT_FALSE(process->exitCode());
	process.reset();
	bool isRemoved = false;
	while (!isRemoved && std::chrono::steady_clock::now() - start < std::chrono::seconds(20))
	{
		std::error_code error;
		isRemoved = std::filesystem::remove(file, error);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	EXPECT_TRUE(isRemoved) << "a child still runs";
}

TEST(PlatformProcess, AMissingProgramIsNothing)
{
	EXPECT_EQ(Process::start(std::filesystem::path(testing::TempDir()) / "no such program.exe", {}, {}), nullptr);
}
