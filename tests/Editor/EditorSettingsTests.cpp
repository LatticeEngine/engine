#include <gtest/gtest.h>

#include <filesystem>
#include <optional>

#include "Asset/SceneFile.h"
#include "EditorSettings.h"

// ADR-0029, section 9: what the editor keeps for the user.

namespace {
	using lattice::editor::EditorSettings;

	class EditorSettingsFiles : public testing::Test {
	protected:
		void SetUp() override
		{
			folder = std::filesystem::path(testing::TempDir()) / "lattice settings" / testing::UnitTest::GetInstance()->current_test_info()->name();
			std::filesystem::remove_all(folder);
		}
		void TearDown() override { std::filesystem::remove_all(folder); }

		std::filesystem::path folder;	// does not exist
	};
}

TEST_F(EditorSettingsFiles, NoProjectIsTrustedAtFirst)
{
	EditorSettings settings(folder);
	EXPECT_FALSE(settings.isTrusted("C:/Games/Castle.lattice"));
	settings.trust("C:/Games/Castle.lattice");
	settings.trust(std::filesystem::path(u8"C:/Games/Ch\u00e2teau.lattice"));
	const EditorSettings next(folder);	// the next run
	EXPECT_TRUE(next.isTrusted("C:/Games/Castle.lattice"));
	EXPECT_TRUE(next.isTrusted("C:/Games/Other/../Castle.lattice"));
	EXPECT_TRUE(next.isTrusted(std::filesystem::path(u8"C:/Games/Ch\u00e2teau.lattice")));
	// A name that begins or ends the same is another project.
	EXPECT_FALSE(next.isTrusted("C:/Games/Castle.lattice2"));
	EXPECT_FALSE(next.isTrusted("Castle.lattice"));
	EXPECT_FALSE(next.isTrusted("C:/Games"));
}

TEST_F(EditorSettingsFiles, KeepsASceneUntilItIsForgotten)
{
	const EditorSettings settings(folder);
	EXPECT_FALSE(settings.keptScene());
	lattice::asset::SceneData scene;
	scene.nodes.push_back({ 5, 0, "lamp", true, {} });
	const std::filesystem::path file = std::filesystem::path(u8"C:/Games/\u00c9t\u00e9.lscene");
	settings.keepScene(scene, file);
	const std::optional<EditorSettings::Recovery> kept = settings.keptScene();
	ASSERT_TRUE(kept);
	EXPECT_EQ(kept->scene, scene);
	EXPECT_TRUE(kept->file == file);
	settings.forgetScene();
	EXPECT_FALSE(settings.keptScene());
}

TEST(EditorSettingsWithoutFolder, KeepsNothing)
{
	EditorSettings settings({});
	settings.trust("C:/Games/Castle.lattice");
	settings.keepScene({}, {});
	settings.forgetScene();
	EXPECT_FALSE(settings.isTrusted("C:/Games/Castle.lattice"));
	EXPECT_FALSE(settings.keptScene());
}
