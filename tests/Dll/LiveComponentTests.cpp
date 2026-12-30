#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <variant>

#include "Engine/GameLibrary.h"
#include "LiveComponent.h"
#include "Math/Quaternion.h"
#include "Scene/Component.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0029, section 9: the crate of the sandbox changes while the program runs. ReloadedGame.cpp is the game, except in the last test.

namespace {
	using lattice::scene::Component;
	using lattice::scene::Node;
	using sandbox::LiveComponent;

	class SandboxLiveComponent : public ::testing::Test {
	protected:
		void SetUp() override
		{
			_folder = std::filesystem::path(testing::TempDir()) / "lattice live"
				/ testing::UnitTest::GetInstance()->current_test_info()->name();
			std::filesystem::remove_all(_folder);
			std::filesystem::create_directories(_folder);
			file = _folder / "Game.dll";
			copies = _folder / "Loaded";
			crate = scene.createNode("crate").handle();
		}

		void TearDown() override
		{
			std::error_code ignored;
			std::filesystem::remove_all(_folder, ignored);
		}

		// As the compiler does.
		void compile(const char* game)
		{
			std::filesystem::copy_file(game, file, std::filesystem::copy_options::overwrite_existing);
			_time += std::chrono::hours(1);
			std::filesystem::last_write_time(file, _time);
		}

		std::size_t count() { return scene.get(crate)->componentCount(); }
		// Of the Spinner on the crate; nothing if there is none.
		std::optional<float> speed()
		{
			for (Component* component : scene.get(crate)->getComponents<Component>()) {
				lattice::scene::Fields fields;
				component->describe(fields);
				if (fields.find("speed") != nullptr)
					return std::get<float>(fields.find("speed")->value());
			}
			return std::nullopt;
		}
		bool hasCopy() const { return std::filesystem::exists(copies / "Game.dll"); }

		std::filesystem::path file;
		std::filesystem::path copies;
		lattice::scene::Scene scene;
		lattice::scene::NodeHandle crate;

	private:
		std::filesystem::path _folder;
		std::filesystem::file_time_type _time = std::filesystem::file_time_type::clock::now();
	};
}

TEST_F(SandboxLiveComponent, PutsTheComponentOnTheNode)
{
	compile(GAME_1);
	LiveComponent live(file, copies, scene, crate, "Spinner");
	EXPECT_EQ(count(), 0u);		// not before update
	EXPECT_TRUE(live.update());
	EXPECT_EQ(count(), 1u);
	EXPECT_EQ(speed(), 1.0f);
}

TEST_F(SandboxLiveComponent, KeepsItWhileTheGameIsTheSame)
{
	compile(GAME_1);
	LiveComponent live(file, copies, scene, crate, "Spinner");
	ASSERT_TRUE(live.update());
	const Component* component = scene.get(crate)->getComponent<Component>();
	EXPECT_FALSE(live.update());
	EXPECT_EQ(count(), 1u);
	EXPECT_EQ(scene.get(crate)->getComponent<Component>(), component);
}

TEST_F(SandboxLiveComponent, ReplacesItWhenTheGameChanges)
{
	compile(GAME_1);
	LiveComponent live(file, copies, scene, crate, "Spinner");
	ASSERT_TRUE(live.update());
	scene.update(0.1f);
	compile(GAME_2);
	EXPECT_TRUE(live.update());
	EXPECT_EQ(count(), 1u);		// not both
	EXPECT_EQ(speed(), -1.0f);
	scene.update(0.1f);			// calls the new code
}

TEST_F(SandboxLiveComponent, ABadGameLeavesNoComponent)
{
	compile(GAME_1);
	LiveComponent live(file, copies, scene, crate, "Spinner");
	ASSERT_TRUE(live.update());
	std::ofstream(file, std::ios::trunc) << "not a DLL";
	std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() + std::chrono::hours(9));
	EXPECT_FALSE(live.update());
	EXPECT_EQ(count(), 0u);
	scene.update(0.1f);

	compile(GAME_2);	// repaired
	EXPECT_TRUE(live.update());
	EXPECT_EQ(speed(), -1.0f);
}

// Only the second version has a Door.
TEST_F(SandboxLiveComponent, WaitsForAGameThatHasTheType)
{
	compile(GAME_1);
	LiveComponent live(file, copies, scene, crate, "Door");
	EXPECT_FALSE(live.update());
	EXPECT_EQ(count(), 0u);
	compile(GAME_2);
	EXPECT_TRUE(live.update());
	EXPECT_EQ(count(), 1u);
}

// The scene lives longer: it must not find a component whose code is gone.
TEST_F(SandboxLiveComponent, TakesItsComponentWithIt)
{
	compile(GAME_1);
	{
		LiveComponent live(file, copies, scene, crate, "Spinner");
		ASSERT_TRUE(live.update());
		EXPECT_TRUE(hasCopy());
	}
	EXPECT_EQ(count(), 0u);
	EXPECT_FALSE(hasCopy());
	scene.update(0.1f);
}

TEST_F(SandboxLiveComponent, TheNodeCanBeDestroyedFirst)
{
	compile(GAME_1);
	{
		LiveComponent live(file, copies, scene, crate, "Spinner");
		ASSERT_TRUE(live.update());
		scene.destroy(*scene.get(crate));
		scene.flushDestroyed();
		compile(GAME_2);
		EXPECT_FALSE(live.update());
	}
	EXPECT_FALSE(hasCopy());
}

// The game of the sandbox itself. Which way it turns is up to it.
TEST_F(SandboxLiveComponent, TheGameOfTheSandboxTurnsTheCrate)
{
	compile(SANDBOX_GAME);
	Node& node = *scene.get(crate);
	node.addComponent<lattice::scene::Transform>();
	LiveComponent live(file, copies, scene, crate, "Spin");
	ASSERT_TRUE(live.update());
	EXPECT_TRUE(node.transform()->isInterpolated());	// drawn smoothly between two steps
	const lattice::math::Quat before = node.transform()->rotation();
	for (int i = 0; i < 10; ++i)
		scene.fixedUpdate(0.02f);
	EXPECT_LT(std::abs(before.dotProduct(node.transform()->rotation())), 0.99999f);
}
