#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "CommandRunner.h"
#include "Logging/Level.h"

// ADR-0029, section 10: the commands that the editor runs.

namespace {
	using lattice::editor::Command;
	using lattice::editor::CommandRunner;
	using lattice::logging::Level;

	Command cmake(std::vector<std::string> arguments)
	{
		return { LATTICE_CMAKE, std::move(arguments), testing::TempDir() };
	}

	std::optional<bool> runAll(std::vector<Command> commands)
	{
		std::optional<bool> result;
		CommandRunner runner;
		runner.run("Test", std::move(commands), [&](bool isRight) {
			EXPECT_FALSE(runner.isRunning());	// something else can be run
			result = isRight;
		});
		const auto start = std::chrono::steady_clock::now();
		while (runner.isRunning() && std::chrono::steady_clock::now() - start < std::chrono::seconds(30))
		{
			runner.update();
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		return result;
	}

	const std::filesystem::path kMade = std::filesystem::path(testing::TempDir()) / "lattice runner";
}

TEST(EditorCommandRunner, RunsThemInOrder)
{
	std::filesystem::remove_all(kMade);
	EXPECT_EQ(runAll({ cmake({ "-E", "make_directory", "lattice runner" }), cmake({ "-E", "touch", "lattice runner/file" }) }), true);
	EXPECT_TRUE(std::filesystem::exists(kMade / "file"));
}

TEST(EditorCommandRunner, StopsAtTheFirstThatFails)
{
	std::filesystem::remove_all(kMade);
	EXPECT_EQ(runAll({ cmake({ "-E", "false" }), cmake({ "-E", "make_directory", "lattice runner" }) }), false);
	EXPECT_FALSE(std::filesystem::exists(kMade));
}

TEST(EditorCommandRunner, AProgramThatDoesNotExistFails)
{
	EXPECT_EQ(runAll({ { "C:/no such program.exe", {}, {} } }), false);
}

TEST(EditorCommandRunner, FindsTheErrors)
{
	EXPECT_EQ(CommandRunner::levelOf("C:\\a.cpp(3,1): error C2065: 'x': undeclared identifier"), Level::Error);
	EXPECT_EQ(CommandRunner::levelOf("LINK : fatal error LNK1104: cannot open file"), Level::Error);
	EXPECT_EQ(CommandRunner::levelOf("CMake Error at CMakeLists.txt:3"), Level::Error);
	EXPECT_EQ(CommandRunner::levelOf("a.cpp(3,1): warning C4100: unreferenced"), Level::Warn);
	EXPECT_EQ(CommandRunner::levelOf("  error_page.cpp"), Level::Info);
	EXPECT_EQ(CommandRunner::levelOf(""), Level::Info);
}
