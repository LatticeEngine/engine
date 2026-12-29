#include <gtest/gtest.h>

#include <filesystem>

#include "Platform/Platform.h"

// ADR-0029, section 11: platform::userDataDirectory(), where the log goes when the folder of the executable is protected.

namespace {
	using namespace lattice::platform;
	namespace fs = std::filesystem;
}

TEST(UserDataDirectory, IsTheFolderOfTheProgramInTheOneOfTheUser)
{
	const fs::path directory = userDataDirectory("lattice_no_such_program");
	ASSERT_FALSE(directory.empty());
	EXPECT_TRUE(directory.is_absolute());
	EXPECT_EQ(directory.filename(), "lattice_no_such_program");
	EXPECT_TRUE(fs::is_directory(directory.parent_path()));
}

TEST(UserDataDirectory, OnlyNamesTheFolder)
{
	// Creating it is up to the one who writes in it.
	const fs::path directory = userDataDirectory("lattice_no_such_program");
	ASSERT_FALSE(directory.empty());
	EXPECT_FALSE(fs::exists(directory));
}

TEST(UserDataDirectory, IsNotTheSameForTwoPrograms)
{
	EXPECT_NE(userDataDirectory("lattice_one"), userDataDirectory("lattice_two"));
}
