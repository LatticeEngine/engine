#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "Asset/SceneFile.h"
#include "EditorApp.h"
#include "EditorSettings.h"
#include "Logging/LogHistory.h"
#include "Platform/Platform.h"
#include "SceneEditor.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "UI/Dialog.h"

// ADR-0029, step 13: the game in the editor, loaded again while it runs. ReloadedGame.cpp is the game. On Direct3D 12 alone: nothing here is
// drawn in another way by Vulkan.

namespace {
	using lattice::editor::EditorApp;
	using lattice::editor::EditorSettings;
	using lattice::scene::Component;
	using lattice::scene::Node;

	// Runs steps one after the other: each one is called at each frame until it returns true.
	class SteppedEditor final : public EditorApp {
	public:
		SteppedEditor(std::filesystem::path file, std::filesystem::path settings)
			: EditorApp(hidden(), std::move(file), std::make_shared<lattice::logging::LogHistory>()), _settings(std::move(settings)) {}

		std::vector<std::function<bool()>> steps;

	protected:
		std::filesystem::path settingsFolder() const override { return _settings; }
		void onRender(float) override
		{
			if (_step == steps.size())
			{
				requestQuit();
				return;
			}
			if (steps[_step]())
			{
				++_step;
				_start = std::chrono::steady_clock::now();
			}
			else if (std::chrono::steady_clock::now() - _start > std::chrono::seconds(20))
			{
				ADD_FAILURE() << "step " << _step << " never ends";
				requestQuit();
			}
		}

	private:
		static lattice::engine::ApplicationDesc hidden()
		{
			lattice::engine::ApplicationDesc desc;
			desc.window.title = "Lattice test";
			desc.window.width = 900;
			desc.window.height = 600;
			desc.window.visible = false;
			return desc;
		}

		std::filesystem::path _settings;
		std::size_t _step = 0;
		std::chrono::steady_clock::time_point _start = std::chrono::steady_clock::now();
	};

	class EditorGame : public testing::Test {
	protected:
		void SetUp() override
		{
			const std::string test = testing::UnitTest::GetInstance()->current_test_info()->name();
			folder = std::filesystem::path(testing::TempDir()) / "lattice editor game" / test;
			std::filesystem::remove_all(folder);
			std::filesystem::create_directories(folder / "Assets");
			project = folder / "Test.lattice";
			std::ofstream(project) << "game = " << test << "\nscene = First.lscene\n";
			_library = lattice::platform::executableDirectory() / (test + "_game.dll");

			lattice::asset::SceneData scene;
			scene.nodes.push_back({ 7, 0, "crate", true, { { "Spinner", { { "speed", 3.0f } } } } });
			ASSERT_TRUE(lattice::asset::saveSceneFile(folder / "Assets" / "First.lscene", scene));
		}
		void TearDown() override
		{
			std::error_code ignored;
			std::filesystem::remove(_library, ignored);
			std::filesystem::remove_all(folder, ignored);
		}

		// As the compiler does.
		void compile(const char* game)
		{
			std::filesystem::copy_file(game, _library, std::filesystem::copy_options::overwrite_existing);
			_time += std::chrono::hours(1);
			std::filesystem::last_write_time(_library, _time);
		}

		// Of the Spinner of the crate. Nothing if its code is not there.
		static std::optional<float> speed(EditorApp& app)
		{
			Node* const crate = app.scene().findById(7);
			if (crate == nullptr)
				return std::nullopt;
			for (Component* component : crate->getComponents<Component>())
			{
				lattice::scene::Fields fields;
				component->describe(fields);
				if (fields.find("speed") != nullptr)
					return std::get<float>(fields.find("speed")->value());
			}
			return std::nullopt;
		}

		std::filesystem::path folder;
		std::filesystem::path project;

	private:
		std::filesystem::path _library;
		std::filesystem::file_time_type _time = std::filesystem::file_time_type::clock::now();
	};
}

TEST_F(EditorGame, IsLoadedAgainWithTheSceneAsItWas)
{
	compile(GAME_1);
	EditorSettings(folder / "settings").trust(project);
	SteppedEditor app(project, folder / "settings");
	app.steps = {
		[&] {
			EXPECT_TRUE(app.isGameLoaded());
			EXPECT_FALSE(app.dialog().isOpen());
			EXPECT_EQ(speed(app), 3.0f);
			EXPECT_TRUE(app.editor().setField(7, 0, "speed", 5.0f));
			app.editor().select(7);
			EXPECT_EQ(app.editor().types().find("Door"), nullptr);
			compile(GAME_2);
			return true;
		},
		[&] { return app.editor().types().find("Door") != nullptr; },	// by itself
		[&] {
			EXPECT_EQ(speed(app), 5.0f);
			EXPECT_EQ(app.editor().selected(), 7u);
			EXPECT_TRUE(app.editor().isModified());
			app.editor().undo();		// a change made before the new code
			EXPECT_EQ(speed(app), 3.0f);
			EXPECT_FALSE(app.editor().isModified());
			return true;
		},
	};
	EXPECT_EQ(app.run(), 0);
}

// The code is broken, or the game was never compiled.
TEST_F(EditorGame, ABadGameLosesNothing)
{
	compile(GAME_1);
	EditorSettings(folder / "settings").trust(project);
	SteppedEditor app(project, folder / "settings");
	app.steps = {
		[&] { compile(NOT_A_GAME); return true; },
		[&] { return !app.isGameLoaded(); },
		[&] {
			EXPECT_EQ(speed(app), std::nullopt);
			if (Node* const crate = app.scene().findById(7))
				EXPECT_EQ(crate->componentCount(), 1u);	// kept, without its code
			else
				ADD_FAILURE() << "the crate is gone";
			compile(GAME_1);
			return true;
		},
		[&] { return app.isGameLoaded(); },
		[&] { EXPECT_EQ(speed(app), 3.0f); return true; },
	};
	EXPECT_EQ(app.run(), 0);
}

TEST_F(EditorGame, AsksBeforeItRunsTheCode)
{
	compile(GAME_1);
	{
		SteppedEditor app(project, folder / "settings");
		app.steps = {
			[&] {
				EXPECT_TRUE(app.dialog().isOpen());
				EXPECT_FALSE(app.isGameLoaded());
				EXPECT_NE(app.scene().findById(7), nullptr);	// the scene is there
				app.dialog().answer(1);		// no
				compile(GAME_2);
				return true;
			},
			[&, frames = 0]() mutable { return ++frames > 90; },	// longer than two checks
			[&] { EXPECT_FALSE(app.isGameLoaded()); return true; },
		};
		EXPECT_EQ(app.run(), 0);
	}
	{
		SteppedEditor app(project, folder / "settings");
		app.steps = {
			[&] {
				EXPECT_TRUE(app.dialog().isOpen());	// a no is not kept
				app.dialog().answer(0);
				return true;
			},
			[&] { return app.isGameLoaded(); },
			[&] { EXPECT_EQ(speed(app), 3.0f); return true; },
		};
		EXPECT_EQ(app.run(), 0);
	}
	EXPECT_TRUE(EditorSettings(folder / "settings").isTrusted(project));
}
