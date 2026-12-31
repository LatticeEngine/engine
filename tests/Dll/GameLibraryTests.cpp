#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <variant>

#include "Engine/GameLibrary.h"
#include "Scene/Component.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

// ADR-0029, section 9: the DLL of a game, loaded again without closing the program. ReloadedGame.cpp is the game.

namespace {
	using lattice::engine::GameLibrary;

	constexpr std::size_t kEngineTypes = 5;

	class EngineGameLibrary : public ::testing::Test {
	protected:
		void SetUp() override
		{
			_folder = std::filesystem::path(testing::TempDir()) / std::filesystem::path(u8"lattice game \u00e9")
				/ testing::UnitTest::GetInstance()->current_test_info()->name();
			std::filesystem::remove_all(_folder);
			std::filesystem::create_directories(_folder);
			file = _folder / "Game.dll";
			copies = _folder / "Loaded" / "Copies";		// does not exist
		}

		void TearDown() override
		{
			std::error_code ignored;
			std::filesystem::remove_all(_folder, ignored);
		}

		// As the compiler does. The time only has to be another one.
		void compile(const char* game)
		{
			std::error_code error;
			std::filesystem::copy_file(game, file, std::filesystem::copy_options::overwrite_existing, error);
			ASSERT_FALSE(error) << "the file is locked: " << error.message();
			_time -= std::chrono::hours(1);		// an older file is another one too
			std::filesystem::last_write_time(file, _time);
		}

		// The speed of a new Spinner. Nothing of the game is left after it.
		static float speed(const GameLibrary& game)
		{
			const lattice::scene::ComponentType* type = game.types().find("Spinner");
			if (type == nullptr)
				return 0.0f;
			lattice::scene::Scene scene;
			lattice::scene::Fields fields;
			type->addTo(scene.createNode("crate")).describe(fields);
			return std::get<float>(fields.find("speed")->value());
		}

		bool hasCopy() const
		{
			return std::filesystem::exists(copies) && !std::filesystem::is_empty(copies);
		}

		std::filesystem::path file;
		std::filesystem::path copies;

	private:
		std::filesystem::path _folder;
		std::filesystem::file_time_type _time = std::filesystem::file_time_type::clock::now();
	};
}

TEST_F(EngineGameLibrary, HasTheTypesOfTheEngineAtFirst)
{
	const GameLibrary game(file, copies);
	EXPECT_FALSE(game.isLoaded());
	EXPECT_EQ(game.types().all().size(), kEngineTypes);
	EXPECT_NE(game.types().find("Light"), nullptr);
}

TEST_F(EngineGameLibrary, AddsTheComponentsOfTheGame)
{
	compile(GAME_1);
	GameLibrary game(file, copies);
	ASSERT_TRUE(game.load());
	EXPECT_TRUE(game.isLoaded());
	EXPECT_EQ(game.types().all().size(), kEngineTypes + 1);
	EXPECT_EQ(speed(game), 1.0f);
}

TEST_F(EngineGameLibrary, ForgetsThemWhenItIsClosed)
{
	compile(GAME_1);
	GameLibrary game(file, copies);
	ASSERT_TRUE(game.load());
	EXPECT_TRUE(hasCopy());
	game.unload();
	EXPECT_FALSE(game.isLoaded());
	EXPECT_EQ(game.types().all().size(), kEngineTypes);
	EXPECT_EQ(game.types().find("Spinner"), nullptr);
	EXPECT_FALSE(hasCopy());
	game.unload();	// nothing to do
	EXPECT_EQ(game.types().all().size(), kEngineTypes);
}

TEST_F(EngineGameLibrary, IsClosedWithTheObject)
{
	compile(GAME_1);
	{
		GameLibrary game(file, copies);
		ASSERT_TRUE(game.load());
	}
	EXPECT_FALSE(hasCopy());
}

TEST_F(EngineGameLibrary, TheGameChangesWhileTheProgramRuns)
{
	compile(GAME_1);
	GameLibrary game(file, copies);
	ASSERT_TRUE(game.load());
	EXPECT_EQ(speed(game), 1.0f);
	EXPECT_FALSE(game.hasChanged());

	compile(GAME_2);	// while the first one is open
	EXPECT_TRUE(game.hasChanged());
	EXPECT_EQ(speed(game), 1.0f);	// until it is asked for
	ASSERT_TRUE(game.load());
	EXPECT_FALSE(game.hasChanged());
	EXPECT_EQ(speed(game), -1.0f);
	EXPECT_NE(game.types().find("Door"), nullptr);
	EXPECT_EQ(game.types().all().size(), kEngineTypes + 2);

	compile(GAME_1);	// and back
	ASSERT_TRUE(game.load());
	EXPECT_EQ(speed(game), 1.0f);
	EXPECT_EQ(game.types().find("Door"), nullptr);
}

// Any other time: a new compilation gives a later one, an old version put back an earlier one.
TEST_F(EngineGameLibrary, ALaterOrAnEarlierFileHasChanged)
{
	compile(GAME_1);
	GameLibrary game(file, copies);
	ASSERT_TRUE(game.load());
	const std::filesystem::file_time_type loaded = std::filesystem::last_write_time(file);
	EXPECT_FALSE(game.hasChanged());
	std::filesystem::last_write_time(file, loaded + std::chrono::hours(1));
	EXPECT_TRUE(game.hasChanged());
	std::filesystem::last_write_time(file, loaded - std::chrono::hours(1));
	EXPECT_TRUE(game.hasChanged());
	std::filesystem::last_write_time(file, loaded);
	EXPECT_FALSE(game.hasChanged());
}

// The program crashed: it could not delete its copy.
TEST_F(EngineGameLibrary, ReplacesACopyLeftByACrash)
{
	std::filesystem::create_directories(copies);
	std::filesystem::copy_file(GAME_1, copies / file.filename());
	compile(GAME_2);
	GameLibrary game(file, copies);
	ASSERT_TRUE(game.load());
	EXPECT_EQ(speed(game), -1.0f);
}

TEST_F(EngineGameLibrary, WithoutAFileNothingIsLoaded)
{
	GameLibrary game(file, copies);
	EXPECT_FALSE(game.hasChanged());
	EXPECT_FALSE(game.load());
	EXPECT_FALSE(game.isLoaded());
	EXPECT_FALSE(game.hasChanged());
	compile(GAME_1);
	EXPECT_TRUE(game.hasChanged());
	EXPECT_TRUE(game.load());
}

// The code of the game was broken, then repaired.
TEST_F(EngineGameLibrary, ABadFileLeavesTheTypesOfTheEngine)
{
	compile(GAME_1);
	GameLibrary game(file, copies);
	ASSERT_TRUE(game.load());

	std::ofstream(file, std::ios::trunc) << "not a DLL";
	EXPECT_FALSE(game.load());
	EXPECT_FALSE(game.isLoaded());
	EXPECT_EQ(game.types().all().size(), kEngineTypes);
	EXPECT_FALSE(game.hasChanged());	// not tried again and again

	compile(GAME_2);
	EXPECT_TRUE(game.hasChanged());
	EXPECT_TRUE(game.load());
	EXPECT_EQ(speed(game), -1.0f);
}

// Its objects may not have the same size as ours.
TEST_F(EngineGameLibrary, AGameOfAnotherEngineIsRefused)
{
	compile(GAME_OF_ANOTHER_ENGINE);
	GameLibrary game(file, copies);
	EXPECT_FALSE(game.load());
	EXPECT_FALSE(game.isLoaded());
	EXPECT_EQ(game.types().all().size(), kEngineTypes);
	EXPECT_FALSE(hasCopy());
}

TEST_F(EngineGameLibrary, ADllThatIsNotAGameIsRefused)
{
	compile(NOT_A_GAME);
	GameLibrary game(file, copies);
	EXPECT_FALSE(game.load());
	EXPECT_FALSE(game.isLoaded());
	EXPECT_EQ(game.types().all().size(), kEngineTypes);
	EXPECT_FALSE(hasCopy());
}
