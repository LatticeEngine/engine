#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#include "Logging/LogFile.h"
#include "Logging/Logger.h"
#include "Logging/Sink/ConsoleSink.h"

using namespace lattice;
using namespace lattice::logging;

namespace {
	namespace fs = std::filesystem;

	// Gives each test its own folder, removed at the end.
	class LogFolderTest : public ::testing::Test {
	protected:
		void SetUp() override
		{
			folder = fs::temp_directory_path() / "lattice_tests" / "LogFolder"
				/ ::testing::UnitTest::GetInstance()->current_test_info()->name();
			fs::remove_all(folder);
			fs::create_directories(folder);
		}

		void TearDown() override
		{
			std::error_code ignored;
			fs::remove_all(folder, ignored);
		}

		void add(const fs::path& name) const { std::ofstream(folder / name) << "text\n"; }

		std::set<fs::path> names() const
		{
			std::set<fs::path> found;
			for (const fs::directory_entry& entry : fs::directory_iterator(folder))
				found.insert(entry.path().filename());
			return found;
		}

		fs::path folder;
	};

	// The Logger without any sink, as it was before at the end.
	class StartLogFileTest : public LogFolderTest {
	protected:
		void SetUp() override
		{
			LogFolderTest::SetUp();
			Logger::getInstance().clearSinks();
		}

		void TearDown() override
		{
			Logger::getInstance().clearSinks();		// closes the file, which can then be removed
			Logger::getInstance().addSink(std::make_unique<ConsoleSink>());
			LogFolderTest::TearDown();
		}

		static std::string read(const fs::path& path)
		{
			std::ifstream file(path);
			return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
		}

		const std::chrono::system_clock::time_point start = std::chrono::sys_days(std::chrono::year(2026) / 12 / 29) + std::chrono::hours(14);
		const std::string name = "app_2026-12-29_14-00-00.log";
	};
}

TEST(LogFileName, HoldsTheProgramAndTheTime)
{
	using namespace std::chrono;
	const system_clock::time_point start = sys_days(2026y / December / 29) + 14h + 43min + 5s;
	EXPECT_EQ(logFileName("lattice_app", start), "lattice_app_2026-12-29_14-43-05.log");
	// No fraction of a second, and always two digits.
	const system_clock::time_point early = sys_days(2027y / January / 2) + 3h + 4min + 9s + 678ms;
	EXPECT_EQ(logFileName("Game", early), "Game_2027-01-02_03-04-09.log");
}

TEST_F(LogFolderTest, KeepsTheNewestLogs)
{
	// Not created in the order of time: only the names count.
	add("app_2026-12-29_10-00-00.log");
	add("app_2025-01-01_00-00-00.log");
	add("app_2026-12-29_09-59-59.log");
	add("app_2026-02-01_00-00-00.log");

	removeOldLogs(folder, "app", 2);
	EXPECT_EQ(names(), (std::set<fs::path>{ "app_2026-12-29_09-59-59.log", "app_2026-12-29_10-00-00.log" }));
}

TEST_F(LogFolderTest, RemovesNothingWhenThereAreFewLogs)
{
	add("app_2026-12-29_10-00-00.log");
	add("app_2026-12-29_11-00-00.log");
	removeOldLogs(folder, "app", 2);
	EXPECT_EQ(names().size(), 2u);
	removeOldLogs(folder, "app", 5);
	EXPECT_EQ(names().size(), 2u);
}

TEST_F(LogFolderTest, NeverTouchesOtherFiles)
{
	add("app.exe");
	add("app_notes.log");
	add("app_tool_2026-12-29_10-00-00.log");	// of the program "app_tool"
	add(u8"\u65e5\u8a18.log");					// not in the code page of most machines
	fs::create_directory(folder / "app_2020-01-01_00-00-00.log");	// a folder with the name of a log
	add("app_2026-12-29_10-00-00.log");

	removeOldLogs(folder, "app", 0);
	EXPECT_EQ(names(), (std::set<fs::path>{ "app.exe", "app_notes.log", "app_tool_2026-12-29_10-00-00.log",
		u8"\u65e5\u8a18.log", "app_2020-01-01_00-00-00.log" }));
}

TEST_F(LogFolderTest, LeavesTheLogOfARunStillGoing)
{
	add("app_2026-12-29_08-00-00.log");
	add("app_2026-12-29_09-00-00.log");
	add("app_2026-12-29_10-00-00.log");
	const std::ofstream stillOpen(folder / "app_2026-12-29_08-00-00.log", std::ios::app);
	ASSERT_TRUE(stillOpen.is_open());

	EXPECT_NO_THROW(removeOldLogs(folder, "app", 1));
	EXPECT_FALSE(names().contains("app_2026-12-29_09-00-00.log"));	// the one that cannot go does not stop the others
	EXPECT_TRUE(names().contains("app_2026-12-29_10-00-00.log"));
}

TEST_F(LogFolderTest, AcceptsAMissingFolder)
{
	EXPECT_NO_THROW(removeOldLogs(folder / "missing", "app", 5));
	EXPECT_FALSE(fs::exists(folder / "missing"));
}

TEST_F(StartLogFileTest, SendsTheMessagesToAFileOfTheFirstFolder)
{
	const std::vector<fs::path> folders{ folder / "first", folder / "second" };	// neither exists yet
	EXPECT_EQ(startLogFile(folders, "app", start), folder / "first" / name);

	LATTICE_LOG_WARN(Core, "x = {}", 3);
	EXPECT_NE(read(folder / "first" / name).find("[WARNING] - [CORE] - x = 3"), std::string::npos);
	EXPECT_FALSE(fs::exists(folder / "second"));
}

TEST_F(StartLogFileTest, TriesTheNextFolderWhenOneRefuses)
{
	add("blocked");	// a file: no folder can have this name
	const std::vector<fs::path> folders{ fs::path(), folder / "blocked", folder / "second" };
	EXPECT_EQ(startLogFile(folders, "app", start), folder / "second" / name);

	LATTICE_LOG_WARN(Core, "here");
	EXPECT_NE(read(folder / "second" / name).find("here"), std::string::npos);
}

TEST_F(StartLogFileTest, GivesAnEmptyPathWhenNoFolderAccepts)
{
	add("blocked");
	const std::vector<fs::path> folders{ folder / "blocked" };
	EXPECT_TRUE(startLogFile(folders, "app", start).empty());
	EXPECT_TRUE(startLogFile({}, "app", start).empty());
	EXPECT_NO_THROW(LATTICE_LOG_WARN(Core, "nowhere"));
	EXPECT_EQ(names(), (std::set<fs::path>{ "blocked" }));
}

TEST_F(StartLogFileTest, KeepsFiveLogsWithTheNewOne)
{
	for (const char* day : { "01", "02", "03", "04", "05", "06" })
		add(std::string("app_2026-12-") + day + "_10-00-00.log");
	const std::vector<fs::path> folders{ folder };
	EXPECT_EQ(startLogFile(folders, "app", start), folder / name);
	EXPECT_EQ(names(), (std::set<fs::path>{ "app_2026-12-03_10-00-00.log", "app_2026-12-04_10-00-00.log",
		"app_2026-12-05_10-00-00.log", "app_2026-12-06_10-00-00.log", name }));
}
