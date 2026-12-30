#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <system_error>
#include <type_traits>
#include <utility>

#include "Platform/DynamicLibrary.h"

// ADR-0029, section 9: a DLL opened and closed while the program runs. SampleLibrary.cpp is the DLL.

namespace {
	using lattice::platform::DynamicLibrary;

	static_assert(!std::is_copy_constructible_v<DynamicLibrary> && !std::is_copy_assignable_v<DynamicLibrary>);
	static_assert(std::is_nothrow_move_constructible_v<DynamicLibrary> && std::is_nothrow_move_assignable_v<DynamicLibrary>);

	// Each test has its own copies of the DLL.
	class PlatformDynamicLibrary : public ::testing::Test {
	protected:
		void SetUp() override
		{
			// A space, and a letter that is not in ASCII.
			_folder = std::filesystem::path(testing::TempDir()) / std::filesystem::path(u8"lattice dll \u00e9")
				/ testing::UnitTest::GetInstance()->current_test_info()->name();
			std::filesystem::remove_all(_folder);
			std::filesystem::create_directories(_folder);
		}

		void TearDown() override
		{
			std::error_code ignored;
			std::filesystem::remove_all(_folder, ignored);
		}

		std::filesystem::path copy(const char* name) const
		{
			std::filesystem::copy_file(LATTICE_SAMPLE_LIBRARY, _folder / name);
			return _folder / name;
		}

		// Windows refuses to delete the file of an open DLL.
		static bool isOpen(const std::filesystem::path& file)
		{
			std::error_code error;
			return !std::filesystem::remove(file, error);
		}

		std::filesystem::path _folder;
	};
}

TEST_F(PlatformDynamicLibrary, CallsAFunction)
{
	const std::optional<DynamicLibrary> library = DynamicLibrary::load(copy("Sample.dll"));
	ASSERT_TRUE(library.has_value());
	auto* add = library->function<int(int, int)>("add");
	ASSERT_NE(add, nullptr);
	EXPECT_EQ(add(2, 3), 5);
	EXPECT_EQ(library->function<int()>("missing"), nullptr);
}

TEST_F(PlatformDynamicLibrary, RefusesWhatIsNotADll)
{
	EXPECT_FALSE(DynamicLibrary::load(_folder / "Missing.dll").has_value());
	std::ofstream(_folder / "Text.dll") << "not a DLL";
	EXPECT_FALSE(DynamicLibrary::load(_folder / "Text.dll").has_value());
}

// Windows would look for it in several folders, where anyone could have put another one. This one exists.
TEST_F(PlatformDynamicLibrary, RefusesAPathThatIsNotFull)
{
	EXPECT_FALSE(DynamicLibrary::load("version.dll").has_value());
	EXPECT_FALSE(DynamicLibrary::load("").has_value());
}

TEST_F(PlatformDynamicLibrary, IsClosedWithTheObject)
{
	const std::filesystem::path file = copy("Sample.dll");
	{
		const std::optional<DynamicLibrary> library = DynamicLibrary::load(file);
		ASSERT_TRUE(library.has_value());
		EXPECT_TRUE(isOpen(file));
	}
	EXPECT_FALSE(isOpen(file));
}

TEST_F(PlatformDynamicLibrary, StartsAgainWhenItIsLoadedAgain)
{
	const std::filesystem::path file = copy("Sample.dll");
	for (int i = 0; i < 2; ++i) {
		const std::optional<DynamicLibrary> library = DynamicLibrary::load(file);
		ASSERT_TRUE(library.has_value());
		auto* countCalls = library->function<int()>("countCalls");
		ASSERT_NE(countCalls, nullptr);
		EXPECT_EQ(countCalls(), 1);
		EXPECT_EQ(countCalls(), 2);
	}
}

TEST_F(PlatformDynamicLibrary, MovingItDoesNotCloseIt)
{
	const std::filesystem::path file = copy("Sample.dll");
	std::optional<DynamicLibrary> first = DynamicLibrary::load(file);
	ASSERT_TRUE(first.has_value());
	std::optional<DynamicLibrary> second(std::move(*first));
	EXPECT_EQ(first->function<int(int, int)>("add"), nullptr);	// it has nothing left
	first.reset();
	auto* add = second->function<int(int, int)>("add");
	ASSERT_NE(add, nullptr);
	EXPECT_EQ(add(2, 3), 5);
	second.reset();
	EXPECT_FALSE(isOpen(file));
}

TEST_F(PlatformDynamicLibrary, ReplacingItClosesTheOldOne)
{
	const std::filesystem::path oldFile = copy("Old.dll");
	const std::filesystem::path newFile = copy("New.dll");
	std::optional<DynamicLibrary> library = DynamicLibrary::load(oldFile);
	std::optional<DynamicLibrary> other = DynamicLibrary::load(newFile);
	ASSERT_TRUE(library.has_value() && other.has_value());
	*library = std::move(*other);
	EXPECT_FALSE(isOpen(oldFile));
	EXPECT_TRUE(isOpen(newFile));
	DynamicLibrary& same = *library;
	*library = std::move(same);		// into itself: nothing changes
	EXPECT_TRUE(isOpen(newFile));
	EXPECT_NE(library->function<int(int, int)>("add"), nullptr);
}
