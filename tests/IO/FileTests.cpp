#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "IO/File.h"

// Whole files, and the one that is replaced without a risk (ADR-0029, section 5).

namespace {
	namespace fs = std::filesystem;
	using lattice::io::readFile;
	using lattice::io::replaceFile;
	using Bytes = std::vector<std::byte>;

	class IOFile : public ::testing::Test {
	protected:
		void SetUp() override
		{
			_folder = fs::path(testing::TempDir()) / fs::path(u8"lattice io \u00e9") / testing::UnitTest::GetInstance()->current_test_info()->name();
			fs::remove_all(_folder);
			fs::create_directories(_folder);
			file = _folder / "Level.lscene";
			temporary = _folder / "Level.lscene.tmp";
		}
		void TearDown() override
		{
			std::error_code ignored;
			fs::remove_all(_folder, ignored);
		}

		fs::path file;
		fs::path temporary;

	private:
		fs::path _folder;
	};

	// With the bytes that a text file would change: 10, 13, 26 and 0.
	Bytes sample(std::size_t size)
	{
		Bytes bytes;
		for (std::size_t i = 0; i < size; ++i)
			bytes.push_back(static_cast<std::byte>(i % 251));
		return bytes;
	}
}

TEST_F(IOFile, IsReadBack)
{
	for (const std::size_t size : { 0, 1, 1000, 300000 }) {
		ASSERT_TRUE(replaceFile(file, sample(size))) << size;
		EXPECT_EQ(fs::file_size(file), size);
		const std::optional<Bytes> read = readFile(file);
		ASSERT_TRUE(read.has_value()) << size;
		EXPECT_EQ(*read, sample(size));
	}
}

TEST_F(IOFile, WhatIsNotAFileIsNotRead)
{
	EXPECT_FALSE(readFile(file).has_value());
	EXPECT_FALSE(readFile(file.parent_path()).has_value());
	EXPECT_FALSE(readFile({}).has_value());
}

TEST_F(IOFile, ReplacesTheOldOneAndLeavesNothingElse)
{
	ASSERT_TRUE(replaceFile(file, sample(1000)));
	ASSERT_TRUE(replaceFile(file, sample(10)));
	EXPECT_EQ(readFile(file), sample(10));
	EXPECT_FALSE(fs::exists(temporary));
}

// A crash of the past left its file: it is not in the way.
TEST_F(IOFile, ReplacesATemporaryLeftByACrash)
{
	std::ofstream(temporary) << "half of a scene, longer than the new one";
	ASSERT_TRUE(replaceFile(file, sample(10)));
	EXPECT_EQ(readFile(file), sample(10));
	EXPECT_FALSE(fs::exists(temporary));
}

TEST_F(IOFile, KeepsTheOldOneIfItCannotReplaceIt)
{
	ASSERT_TRUE(replaceFile(file, sample(1000)));
	{
		std::ifstream held(file, std::ios::binary);		// Windows refuses to replace a file that is open
		ASSERT_TRUE(held.is_open());
		EXPECT_FALSE(replaceFile(file, sample(10)));
	}
	EXPECT_EQ(readFile(file), sample(1000));
	EXPECT_FALSE(fs::exists(temporary));
}

// The new bytes cannot even be written: the old ones were not touched.
TEST_F(IOFile, KeepsTheOldOneIfItCannotWrite)
{
	ASSERT_TRUE(replaceFile(file, sample(1000)));
	fs::create_directories(temporary / "in the way");
	EXPECT_FALSE(replaceFile(file, sample(10)));
	EXPECT_EQ(readFile(file), sample(1000));
}

TEST_F(IOFile, TheFolderMustExist)
{
	const fs::path elsewhere = file.parent_path() / "missing" / "Level.lscene";
	EXPECT_FALSE(replaceFile(elsewhere, sample(10)));
	EXPECT_FALSE(fs::exists(elsewhere.parent_path()));
}
