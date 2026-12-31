#include <gtest/gtest.h>

#include <filesystem>

#include "Platform/Platform.h"

// ADR-0017, section 5: platform::executableDirectory(), where loadShader finds shaders/.
// The running executable is lattice_platform_tests.exe itself.

namespace {
	using namespace lattice::platform;
	namespace fs = std::filesystem;
}

TEST(ExecutableDirectory, IsAnAbsoluteExistingFolder)
{
	const fs::path directory = executableDirectory();
	ASSERT_FALSE(directory.empty());
	EXPECT_TRUE(directory.is_absolute());
	EXPECT_TRUE(fs::is_directory(directory));
}

TEST(ExecutableDirectory, HoldsTheRunningExecutable)
{
	EXPECT_TRUE(fs::exists(executableDirectory() / "lattice_platform_tests.exe"));
}

TEST(ExecutableDirectory, DoesNotDependOnTheCurrentDirectory)
{
	const fs::path before = executableDirectory();
	const fs::path previous = fs::current_path();

	fs::current_path(fs::temp_directory_path());
	const fs::path after = executableDirectory();
	fs::current_path(previous);

	EXPECT_EQ(before, after);
}
