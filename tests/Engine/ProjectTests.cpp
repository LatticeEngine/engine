#include <gtest/gtest.h>

#include <filesystem>
#include <optional>

#include "Engine/Project.h"

// ADR-0029, section 10: the file of a project.

namespace {
	using lattice::engine::parseProject;
	using lattice::engine::Project;

	const std::filesystem::path kFile = "C:/Games/Castle.lattice";
}

TEST(EngineProject, HasWhatTheFileSays)
{
	const std::optional<Project> project = parseProject("# a comment\r\n\r\nname = The Castle\r\n  game=castle_game  \r\nassets = Data/All\r\nscene = Levels/First.lscene", kFile);
	ASSERT_TRUE(project);
	EXPECT_EQ(project->name, "The Castle");
	EXPECT_EQ(project->game, "castle_game");
	EXPECT_TRUE(project->file == kFile);
	EXPECT_TRUE(project->assets == std::filesystem::path("C:/Games/Data/All"));
	EXPECT_TRUE(project->scene == std::filesystem::path("Levels/First.lscene"));
}

TEST(EngineProject, AnEmptyFileIsAProject)
{
	const std::optional<Project> project = parseProject("", kFile);
	ASSERT_TRUE(project);
	EXPECT_EQ(project->name, "Castle");
	EXPECT_TRUE(project->game.empty());
	EXPECT_TRUE(project->scene.empty());
	EXPECT_TRUE(project->assets == std::filesystem::path("C:/Games/Assets"));
}

// Notepad.
TEST(EngineProject, TheMarkOfUtf8IsIgnored)
{
	const std::optional<Project> project = parseProject("\xEF\xBB\xBFname = Ch\xC3\xA2teau", kFile);
	ASSERT_TRUE(project);
	EXPECT_EQ(project->name, "Ch\xC3\xA2teau");
}

TEST(EngineProject, ANewerFileCanStillBeRead)
{
	EXPECT_TRUE(parseProject("icon = Castle.ico", kFile));
}

TEST(EngineProject, WhatIsNotAValueIsRefused)
{
	EXPECT_FALSE(parseProject("Castle", kFile));
	EXPECT_FALSE(parseProject("name =", kFile));
	// The game is given to CMake, and is the name of a file.
	for (const char* game : { "game =", "game = a b", "game = ../game", "game = C:/game", "game = --help", "game = a\"b", "game = a;b" })
		EXPECT_FALSE(parseProject(game, kFile)) << game;
	for (const char* path : { "assets = ..", "assets = Data/../../Other", "assets = C:/Windows", "assets = /Windows", "scene = ../Level.lscene", "scene =" })
		EXPECT_FALSE(parseProject(path, kFile)) << path;
}

TEST(EngineProject, AMissingFileIsNothing)
{
	EXPECT_FALSE(lattice::engine::loadProject(std::filesystem::path(testing::TempDir()) / "no such project.lattice"));
}

// The one of the sandbox, which the editor opens by default.
TEST(EngineProject, ReadsTheOneOfTheSandbox)
{
	const std::filesystem::path assets = LATTICE_SANDBOX_ASSETS;
	const std::optional<Project> project = lattice::engine::loadProject(assets.parent_path() / "Sandbox.lattice");
	ASSERT_TRUE(project);
	EXPECT_EQ(project->game, "lattice_sandbox");
	EXPECT_EQ(project->library(), "lattice_sandbox_game");
	EXPECT_TRUE(std::filesystem::exists(project->assets / project->scene));
}
