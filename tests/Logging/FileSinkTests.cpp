#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#include "Logging/Sink/FileSink.h"

using namespace lattice::logging;

namespace {
	namespace fs = std::filesystem;

	// Gives each test its own folder, removed at the end.
	class FileSinkTest : public ::testing::Test {
	protected:
		void SetUp() override
		{
			folder = fs::temp_directory_path() / "lattice_tests" / "FileSink"
				/ ::testing::UnitTest::GetInstance()->current_test_info()->name();
			fs::remove_all(folder);
			fs::create_directories(folder);
		}

		void TearDown() override
		{
			std::error_code ignored;
			fs::remove_all(folder, ignored);
		}

		// What is on the disk now, even if a sink still has the file open.
		static std::string read(const fs::path& path)
		{
			std::ifstream file(path);
			return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
		}

		fs::path folder;
	};
}

TEST_F(FileSinkTest, WritesOneLinePerMessage)
{
	const fs::path path = folder / "run.log";
	{
		FileSink sink(path);
		ASSERT_TRUE(sink.isOpen());
		sink.write(Level::Info, Category::Core, "Hello", "2026-12-29 14:43:05");
		sink.write(Level::Error, Category::Renderer, "No device", "2026-12-29 14:43:06");
	}

	// The whole file is compared: a colour code would be seen.
	EXPECT_EQ(read(path),
		"2026-12-29 14:43:05 - [INFO] - [CORE] - Hello\n"
		"2026-12-29 14:43:06 - [ERROR] - [RENDERER] - No device\n");
}

TEST_F(FileSinkTest, SeriousMessagesAreOnTheDiskAtOnce)
{
	const fs::path path = folder / "run.log";
	FileSink sink(path);
	ASSERT_TRUE(sink.isOpen());

	// The sink is still alive: nothing but write() can have sent them.
	// The others wait in memory: writing to the disk for each message would be slow.
	sink.write(Level::Info, Category::Core, "before", "t");
	EXPECT_EQ(read(path), "");

	sink.write(Level::Warn, Category::Core, "odd", "t");
	EXPECT_EQ(read(path), "t - [INFO] - [CORE] - before\nt - [WARNING] - [CORE] - odd\n");

	sink.write(Level::Critical, Category::Core, "the end", "t");
	EXPECT_NE(read(path).find("the end"), std::string::npos);
}

TEST_F(FileSinkTest, EmptiesAnExistingFile)
{
	const fs::path path = folder / "run.log";
	std::ofstream(path) << "an old run\n";
	{
		FileSink sink(path);
		ASSERT_TRUE(sink.isOpen());
		sink.write(Level::Info, Category::Core, "new", "t");
	}
	EXPECT_EQ(read(path), "t - [INFO] - [CORE] - new\n");
}

TEST_F(FileSinkTest, AcceptsAPathWithAccents)
{
	const fs::path path = folder / u8"journal_\u00e9t\u00e9.log";
	{
		FileSink sink(path);
		ASSERT_TRUE(sink.isOpen());
		sink.write(Level::Info, Category::Core, "Hello", "t");
	}
	EXPECT_EQ(read(path), "t - [INFO] - [CORE] - Hello\n");
}

TEST_F(FileSinkTest, SaysWhenItCannotOpenTheFile)
{
	const fs::path path = folder / "missing" / "run.log";	// the folder does not exist
	FileSink sink(path);
	EXPECT_FALSE(sink.isOpen());
	sink.write(Level::Error, Category::Core, "lost", "t");	// must not crash
	EXPECT_FALSE(fs::exists(path));
}
