#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "Asset/MaterialFile.h"
#include "Asset/SceneFile.h"
#include "SceneTool/SceneAssets.h"

// ADR-0029, section 10: what the package of a game holds.

namespace {
	using lattice::asset::SceneData;
	using lattice::scenetool::assetsOf;

	class SceneAssets : public testing::Test {
	protected:
		void SetUp() override
		{
			folder = std::filesystem::path(testing::TempDir()) / "lattice scene assets";
			std::filesystem::remove_all(folder);
			std::filesystem::create_directories(folder / "Cars");
		}
		void TearDown() override { std::filesystem::remove_all(folder); }

		void write(const char* name) { std::ofstream(folder / name) << "x"; }
		// A scene of one component, with these texts.
		void writeScene(const char* name, const std::vector<std::string>& texts)
		{
			SceneData scene;
			scene.nodes.push_back({ 1, 0, "node", true, { { "Any", {} } } });
			for (const std::string& text : texts)
				scene.nodes[0].components[0].fields.push_back({ "field" + text, text });
			ASSERT_TRUE(lattice::asset::saveSceneFile(folder / name, scene));
		}

		std::filesystem::path folder;
	};
}

TEST_F(SceneAssets, FindsWhatItUsesAndNothingElse)
{
	for (const char* name : { "Cars/Car.lmotif", "Wood.png", "Unused.png", "Unused.lmotif" })
		write(name);
	lattice::asset::MaterialData material;
	material.images = { { "baseColorMap", "Wood.png", true }, { "normalMap", "Gone.png", false } };
	ASSERT_TRUE(lattice::asset::saveMaterialFile(folder / "Wood.lmaterial", material));
	writeScene("First.lscene", { "Cars/Car.lmotif:Wheel", "Wood.lmaterial", "Shapes:Cube", "", "Point" });
	EXPECT_EQ(assetsOf("First.lscene", folder), (std::vector<std::string>{ "Cars/Car.lmotif", "First.lscene", "Wood.lmaterial", "Wood.png" }));
}

// A door that opens another scene, whose door comes back.
TEST_F(SceneAssets, FollowsTheScenes)
{
	write("Tree.lmotif");
	writeScene("First.lscene", { "Second.lscene" });
	writeScene("Second.lscene", { "First.lscene", "Tree.lmotif:Leaf" });
	EXPECT_EQ(assetsOf("First.lscene", folder), (std::vector<std::string>{ "First.lscene", "Second.lscene", "Tree.lmotif" }));
}

TEST_F(SceneAssets, NeverLeavesTheFolder)
{
	std::ofstream(folder.parent_path() / "lattice outside.txt") << "x";
	writeScene("First.lscene", { "../lattice outside.txt", (folder.parent_path() / "lattice outside.txt").string() });
	EXPECT_EQ(assetsOf("First.lscene", folder), std::vector<std::string>{ "First.lscene" });
	std::filesystem::remove(folder.parent_path() / "lattice outside.txt");
}

TEST_F(SceneAssets, WhatCannotBeReadIsAnError)
{
	EXPECT_FALSE(assetsOf("Gone.lscene", folder));
	write("Broken.lscene");
	EXPECT_FALSE(assetsOf("Broken.lscene", folder));
	writeScene("First.lscene", { "Broken.lscene" });
	EXPECT_FALSE(assetsOf("First.lscene", folder));
}
