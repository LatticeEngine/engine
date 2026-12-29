#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "Scene/Component.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

// ADR-0021, step 3: the systems of a scene, found by type.
//
//   scene.addSystem(renderer)      not owned, one per type
//   scene.system<Renderer>()       that system, or nullptr

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::scene::Component;
	using lattice::scene::Node;
	using lattice::scene::Scene;

	// Stands for the Renderer: components register in it.
	struct Drawing {
		std::vector<std::string> log;
	};
	struct Physics {
		int gravity = 0;
	};
	struct FastPhysics : Physics {};

	// Two bases: the address of the second one is not the address of the object.
	struct Audio {
		virtual ~Audio() = default;
		int volume = 3;
	};
	struct Both : Physics, Audio {};

	// Uses the system in every callback, as MeshComponent will; does nothing without it.
	class Drawn : public Component {
	public:
		void onAttach() override { log("attach"); }
		void onEnable() override { log("enable"); }
		void onStart() override { log("start"); }
		void onDisable() override { log("disable"); }
		void onDestroy() override { log("destroy"); }

	private:
		void log(const char* what)
		{
			if (Drawing* drawing = node().scene().system<Drawing>())
				drawing->log.emplace_back(what);
		}
	};

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category category, std::string_view msg, std::string_view) override
		{
			if (category == Category::Core && level >= Level::Error)
				_errors.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
	};

	// The Core errors logged during a test.
	class SceneSystems : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));
		}
		void TearDown() override
		{
			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		std::vector<std::string> errors;

	private:
		Level _previousLevel{ Level::Info };
	};
}

TEST_F(SceneSystems, ANewSceneHasNone)
{
	const Scene scene;
	EXPECT_EQ(scene.system<Drawing>(), nullptr);
	EXPECT_TRUE(errors.empty());	// absent is not an error
}

TEST_F(SceneSystems, IsFoundByItsType)
{
	Drawing drawing;
	Physics physics;
	Scene scene;
	scene.addSystem(drawing);
	EXPECT_EQ(scene.system<Drawing>(), &drawing);
	EXPECT_EQ(scene.system<Physics>(), nullptr);
	scene.addSystem(physics);
	EXPECT_EQ(scene.system<Drawing>(), &drawing);
	EXPECT_EQ(scene.system<Physics>(), &physics);

	// The object itself, not a copy.
	scene.system<Physics>()->gravity = 7;
	EXPECT_EQ(physics.gravity, 7);
	EXPECT_TRUE(errors.empty());
}

TEST_F(SceneSystems, ASecondOfTheSameTypeIsRefused)
{
	Drawing first;
	Drawing second;
	Scene scene;
	scene.addSystem(first);
	scene.addSystem(second);
	EXPECT_EQ(scene.system<Drawing>(), &first);
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Drawing"), std::string::npos) << errors[0];
}

TEST_F(SceneSystems, TheTypeIsExact)
{
	FastPhysics fast;
	Scene scene;
	scene.addSystem(fast);
	EXPECT_EQ(scene.system<FastPhysics>(), &fast);
	EXPECT_EQ(scene.system<Physics>(), nullptr);

	// The base class is another type: it can have its own.
	scene.addSystem<Physics>(fast);
	EXPECT_EQ(scene.system<Physics>(), &fast);
	EXPECT_TRUE(errors.empty());
}

TEST_F(SceneSystems, ASecondBaseClassKeepsItsOwnAddress)
{
	Both both;
	Scene scene;
	scene.addSystem<Audio>(both);
	ASSERT_EQ(scene.system<Audio>(), static_cast<Audio*>(&both));
	EXPECT_EQ(scene.system<Audio>()->volume, 3);
}

TEST_F(SceneSystems, EachSceneHasItsOwn)
{
	Drawing drawing;
	Scene with;
	const Scene without;
	with.addSystem(drawing);
	EXPECT_EQ(without.system<Drawing>(), nullptr);
}

TEST_F(SceneSystems, ComponentsReachThemInEveryCallback)
{
	Drawing drawing;
	Scene scene;
	scene.addSystem(drawing);
	Node& node = scene.createNode("A");
	node.addComponent<Drawn>();
	scene.update(0.1f);
	scene.destroy(node);
	scene.flushDestroyed();
	EXPECT_EQ(drawing.log, (std::vector<std::string>{ "attach", "enable", "start", "disable", "destroy" }));
}

TEST_F(SceneSystems, AreStillThereWhileTheSceneIsDestroyed)
{
	Drawing drawing;
	{
		Scene scene;
		scene.addSystem(drawing);
		scene.root().addComponent<Drawn>();
		scene.createNode("A").addComponent<Drawn>();
		drawing.log.clear();
	}
	EXPECT_EQ(drawing.log, (std::vector<std::string>{ "disable", "destroy", "disable", "destroy" }));
}

TEST_F(SceneSystems, AComponentWithoutItsSystemDoesNothing)
{
	Scene scene;
	scene.createNode("A").addComponent<Drawn>();
	scene.update(0.1f);
	EXPECT_TRUE(scene.validate());
	EXPECT_TRUE(errors.empty());
}
