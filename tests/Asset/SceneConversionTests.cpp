#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "Asset/SceneConversion.h"
#include "Asset/SceneFile.h"
#include "Logging/Logger.h"
#include "Logging/Sink/Sink.h"
#include "Scene/Component.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0029, section 5: a scene that runs, and what its file holds.

namespace {
	using lattice::asset::buildScene;
	using lattice::asset::captureScene;
	using lattice::asset::ComponentData;
	using lattice::asset::kNoNodeId;
	using lattice::asset::SceneData;
	using lattice::asset::UnknownComponent;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Vec3;
	using lattice::scene::Component;
	using lattice::scene::ComponentTypes;
	using lattice::scene::Fields;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	class WarningSink final : public lattice::logging::Sink {
	public:
		explicit WarningSink(std::vector<std::string>& warnings) : _warnings(warnings) {}
		void write(Level level, Category category, std::string_view message, std::string_view) override
		{
			if (level == Level::Warn && category == Category::Asset)
				_warnings.emplace_back(message);
		}

	private:
		std::vector<std::string>& _warnings;
	};

	class Lamp final : public Component {
	public:
		using Requires = std::tuple<Transform>;

		void onEnable() override
		{
			++enableCount;
			powerWhenEnabled = power;
		}
		void describe(Fields& fields) override
		{
			fields.add("power", power, [this](float value) { power = value; }).min(0.0f);
			fields.add("on", on, [this](bool value) { on = value; });
		}

		float power = 100.0f;
		bool on = true;
		int enableCount = 0;
		float powerWhenEnabled = -1.0f;
	};

	class Marker final : public Component {};	// without a field
	class Hidden final : public Component {};	// not in the types

	class SceneConversion : public ::testing::Test {
	protected:
		SceneConversion()
		{
			lattice::scene::registerComponents(types);
			types.add<Lamp>("Lamp");
			types.add<Marker>("Marker");
		}
		void SetUp() override
		{
			lattice::Logger::getInstance().clearSinks();
			lattice::Logger::getInstance().addSink(std::make_unique<WarningSink>(warnings));
		}
		void TearDown() override { lattice::Logger::getInstance().clearSinks(); }

		ComponentTypes types;
		std::vector<std::string> warnings;
	};

	using SceneCapture = SceneConversion;
	using SceneBuild = SceneConversion;

	std::vector<std::string> names(const SceneData& data)
	{
		std::vector<std::string> result;
		for (const auto& node : data.nodes)
			result.push_back(node.name);
		return result;
	}
}

// ---- captureScene ----------------------------------------------------------------------------

TEST_F(SceneCapture, AnEmptySceneHasNoNode)
{
	Scene scene;
	EXPECT_TRUE(captureScene(scene, types).nodes.empty());
}

TEST_F(SceneCapture, ParentsComeBeforeTheirChildren)
{
	Scene scene;
	Node& house = scene.createNode("house");
	scene.createNode("tree");
	Node& room = scene.createNode("room", house);
	scene.createNode("bed", room);
	scene.createNode("roof", house);

	const SceneData data = captureScene(scene, types);
	EXPECT_EQ(names(data), (std::vector<std::string>{ "house", "room", "bed", "roof", "tree" }));
	ASSERT_EQ(data.nodes.size(), 5u);
	EXPECT_EQ(data.nodes[0].parent, kNoNodeId);
	EXPECT_EQ(data.nodes[1].parent, data.nodes[0].id);
	EXPECT_EQ(data.nodes[2].parent, data.nodes[1].id);
	EXPECT_EQ(data.nodes[3].parent, data.nodes[0].id);
	EXPECT_EQ(data.nodes[4].parent, kNoNodeId);
}

TEST_F(SceneCapture, AnIdNeverChanges)
{
	Scene scene;
	Node& first = scene.createNode("first");
	Node& second = scene.createNode("second");
	first.setId(42);

	const SceneData data = captureScene(scene, types);
	ASSERT_EQ(data.nodes.size(), 2u);
	EXPECT_EQ(data.nodes[0].id, 42u);
	EXPECT_NE(data.nodes[1].id, kNoNodeId);
	EXPECT_EQ(second.id(), data.nodes[1].id);	// the node remembers it
	EXPECT_EQ(captureScene(scene, types), data);
}

TEST_F(SceneCapture, EachNodeHasItsOwnId)
{
	Scene scene;
	for (int i = 0; i < 200; ++i)
		scene.createNode("node");
	scene.root().child(3).setId(7);
	scene.root().child(5).setId(7);

	std::set<std::uint64_t> ids;
	for (const auto& node : captureScene(scene, types).nodes)
		ids.insert(node.id);
	EXPECT_EQ(ids.size(), 200u);
	EXPECT_FALSE(ids.contains(kNoNodeId));
	EXPECT_EQ(scene.root().child(3).id(), 7u);
}

TEST_F(SceneCapture, KeepsTheComponentsAndTheirValues)
{
	Scene scene;
	Node& node = scene.createNode("lamp");
	Lamp& lamp = node.addComponent<Lamp>();
	node.addComponent<Marker>();
	node.transform()->setPosition(Vec3(1.0f, 2.0f, 3.0f));
	lamp.power = 800.0f;
	lamp.on = false;
	node.setActive(false);

	const SceneData data = captureScene(scene, types);
	ASSERT_EQ(data.nodes.size(), 1u);
	EXPECT_FALSE(data.nodes[0].active);
	const std::vector<ComponentData>& components = data.nodes[0].components;
	ASSERT_EQ(components.size(), 3u);
	EXPECT_EQ(components[0].type, "Transform");	// required by the lamp: added first
	ASSERT_FALSE(components[0].fields.empty());
	EXPECT_EQ(components[0].fields[0], (lattice::asset::FieldData{ "position", Vec3(1.0f, 2.0f, 3.0f) }));
	EXPECT_EQ(components[1], (ComponentData{ "Lamp", { { "power", 800.0f }, { "on", false } } }));
	EXPECT_EQ(components[2], (ComponentData{ "Marker", {} }));
	EXPECT_TRUE(warnings.empty());
}

// Active itself, below a node that is not.
TEST_F(SceneCapture, KeepsTheFlagOfTheNodeItself)
{
	Scene scene;
	Node& parent = scene.createNode("parent");
	scene.createNode("child", parent);
	parent.setActive(false);
	const SceneData data = captureScene(scene, types);
	ASSERT_EQ(data.nodes.size(), 2u);
	EXPECT_FALSE(data.nodes[0].active);
	EXPECT_TRUE(data.nodes[1].active);
}

TEST_F(SceneCapture, LeavesOutWhatIsPendingDestroy)
{
	Scene scene;
	Node& gone = scene.createNode("gone");
	scene.createNode("with it", gone);
	Node& stays = scene.createNode("stays");
	stays.addComponent<Marker>();
	stays.removeComponent(stays.addComponent<Marker>());
	scene.destroy(gone);

	const SceneData data = captureScene(scene, types);
	EXPECT_EQ(names(data), std::vector<std::string>{ "stays" });
	ASSERT_EQ(data.nodes.size(), 1u);
	EXPECT_EQ(data.nodes[0].components.size(), 1u);
}

TEST_F(SceneCapture, WarnsOfAComponentThatIsNotInTheTypes)
{
	Scene scene;
	Node& node = scene.createNode("crate");
	node.addComponent<Hidden>();
	node.addComponent<Marker>();

	const SceneData data = captureScene(scene, types);
	ASSERT_EQ(data.nodes.size(), 1u);
	ASSERT_EQ(data.nodes[0].components.size(), 1u);
	EXPECT_EQ(data.nodes[0].components[0].type, "Marker");
	ASSERT_EQ(warnings.size(), 1u);
	EXPECT_NE(warnings[0].find("crate"), std::string::npos) << warnings[0];
}

TEST_F(SceneCapture, WritesBackAnUnknownComponent)
{
	const ComponentData spin{ "Spin", { { "speed", 2.0f } } };
	Scene scene;
	scene.createNode("fan").addComponent<UnknownComponent>(spin);

	const SceneData data = captureScene(scene, types);
	ASSERT_EQ(data.nodes.size(), 1u);
	EXPECT_EQ(data.nodes[0].components, std::vector<ComponentData>{ spin });
	EXPECT_TRUE(warnings.empty());
}

// ---- buildScene ------------------------------------------------------------------------------

TEST_F(SceneBuild, CreatesTheNodes)
{
	SceneData data;
	data.nodes = {
		{ .id = 5, .name = "house" },
		{ .id = 9, .parent = 5, .name = "room", .active = false },
		{ .id = 2, .parent = 9, .name = "bed" },
		{ .id = 7, .name = "tree" },
	};
	Scene scene;
	scene.createNode("already there");
	buildScene(data, scene, types);

	ASSERT_EQ(scene.root().childCount(), 3u);
	Node& house = scene.root().child(1);
	EXPECT_EQ(house.name(), "house");
	EXPECT_EQ(house.id(), 5u);
	EXPECT_EQ(scene.root().child(2).name(), "tree");
	ASSERT_EQ(house.childCount(), 1u);
	EXPECT_EQ(house.child(0).id(), 9u);
	EXPECT_FALSE(house.child(0).activeSelf());
	ASSERT_EQ(house.child(0).childCount(), 1u);
	EXPECT_EQ(house.child(0).child(0).name(), "bed");
	EXPECT_TRUE(house.child(0).child(0).activeSelf());
	EXPECT_TRUE(scene.validate());
}

TEST_F(SceneBuild, GivesTheValuesBeforeTheFirstOnEnable)
{
	SceneData data;
	data.nodes = { { .id = 1, .name = "lamp", .components = { { "Lamp", { { "power", 800.0f }, { "on", false } } } } } };
	Scene scene;
	buildScene(data, scene, types);

	ASSERT_EQ(scene.root().childCount(), 1u);
	Lamp* lamp = scene.root().child(0).getComponent<Lamp>();
	ASSERT_NE(lamp, nullptr);
	EXPECT_EQ(lamp->power, 800.0f);
	EXPECT_FALSE(lamp->on);
	EXPECT_EQ(lamp->enableCount, 1);
	EXPECT_EQ(lamp->powerWhenEnabled, 800.0f);
}

TEST_F(SceneBuild, AnInactiveNodeIsNotEnabled)
{
	SceneData data;
	data.nodes = {
		{ .id = 1, .name = "off", .active = false, .components = { { "Lamp", {} } } },
		{ .id = 2, .parent = 1, .name = "below", .components = { { "Lamp", {} } } },
	};
	Scene scene;
	buildScene(data, scene, types);
	ASSERT_EQ(scene.root().childCount(), 1u);
	Node& off = scene.root().child(0);
	ASSERT_EQ(off.childCount(), 1u);
	ASSERT_NE(off.getComponent<Lamp>(), nullptr);
	ASSERT_NE(off.child(0).getComponent<Lamp>(), nullptr);
	EXPECT_EQ(off.getComponent<Lamp>()->enableCount, 0);
	EXPECT_EQ(off.child(0).getComponent<Lamp>()->enableCount, 0);
}

// The code of the component changed since the file was written.
TEST_F(SceneBuild, SurvivesAChangeOfTheFields)
{
	SceneData data;
	data.nodes = { { .id = 1, .name = "lamp", .components = { { "Lamp", { { "removed", 3.0f }, { "on", false } } } } } };
	Scene scene;
	buildScene(data, scene, types);
	ASSERT_EQ(scene.root().childCount(), 1u);
	Lamp* lamp = scene.root().child(0).getComponent<Lamp>();
	ASSERT_NE(lamp, nullptr);
	EXPECT_EQ(lamp->power, 100.0f);
	EXPECT_FALSE(lamp->on);
	EXPECT_TRUE(warnings.empty());
}

TEST_F(SceneBuild, WarnsOfAValueThatIsRefused)
{
	SceneData data;
	data.nodes = { { .id = 1, .name = "corner", .components = { { "Lamp", { { "power", true }, { "on", false } } } } } };
	Scene scene;
	buildScene(data, scene, types);
	ASSERT_EQ(scene.root().childCount(), 1u);
	Lamp* lamp = scene.root().child(0).getComponent<Lamp>();
	ASSERT_NE(lamp, nullptr);
	EXPECT_EQ(lamp->power, 100.0f);
	EXPECT_FALSE(lamp->on);		// the next ones are read
	ASSERT_EQ(warnings.size(), 1u);
	for (const std::string_view word : { "corner", "Lamp", "power" })
		EXPECT_NE(warnings[0].find(word), std::string::npos) << warnings[0];
}

// The lamp adds the Transform it requires: the one of the file gives it its values.
TEST_F(SceneBuild, ATransformAfterTheOneWhoRequiresItIsTheSame)
{
	SceneData data;
	data.nodes = { { .id = 1, .name = "lamp", .components = { { "Lamp", {} }, { "Transform", { { "position", Vec3(1.0f, 2.0f, 3.0f) } } } } } };
	Scene scene;
	buildScene(data, scene, types);
	ASSERT_EQ(scene.root().childCount(), 1u);
	Node& node = scene.root().child(0);
	EXPECT_EQ(node.getComponents<Transform>().size(), 1u);
	ASSERT_NE(node.transform(), nullptr);
	EXPECT_EQ(node.transform()->position(), Vec3(1.0f, 2.0f, 3.0f));
	EXPECT_TRUE(warnings.empty());
}

TEST_F(SceneBuild, ASecondTransformIsLeftOut)
{
	SceneData data;
	data.nodes = { { .id = 1, .name = "twice", .components = {
		{ "Transform", { { "position", Vec3(1.0f, 2.0f, 3.0f) } } },
		{ "Transform", { { "position", Vec3(9.0f, 9.0f, 9.0f) } } } } } };
	Scene scene;
	buildScene(data, scene, types);
	ASSERT_EQ(scene.root().childCount(), 1u);
	Node& node = scene.root().child(0);
	ASSERT_EQ(node.getComponents<Transform>().size(), 1u);
	EXPECT_EQ(node.transform()->position(), Vec3(1.0f, 2.0f, 3.0f));
	ASSERT_EQ(warnings.size(), 1u);
	EXPECT_NE(warnings[0].find("twice"), std::string::npos) << warnings[0];
}

TEST_F(SceneBuild, TwoComponentsOfTheSameTypeStayTwo)
{
	SceneData data;
	data.nodes = { { .id = 1, .name = "lamps", .components = { { "Lamp", { { "power", 1.0f } } }, { "Lamp", { { "power", 2.0f } } } } } };
	Scene scene;
	buildScene(data, scene, types);
	ASSERT_EQ(scene.root().childCount(), 1u);
	const std::vector<Lamp*> lamps = scene.root().child(0).getComponents<Lamp>();
	ASSERT_EQ(lamps.size(), 2u);
	EXPECT_EQ(lamps[0]->power, 1.0f);
	EXPECT_EQ(lamps[1]->power, 2.0f);
}

// ---- Both, through the bytes of a file -------------------------------------------------------

TEST_F(SceneConversion, ASceneIsFoundAgain)
{
	Scene scene;
	Node& post = scene.createNode("post");
	post.addComponent<Lamp>().power = 5.0f;
	post.transform()->setScale(Vec3(2.0f, 1.0f, 1.0f));
	Node& fan = scene.createNode("fan", post);
	fan.addComponent<UnknownComponent>(ComponentData{ "Spin", { { "speed", 2.0f } } });
	fan.addComponent<Marker>();
	fan.setActive(false);
	scene.createNode("sky");
	const SceneData saved = captureScene(scene, types);
	ASSERT_EQ(saved.nodes.size(), 3u);

	const std::optional<SceneData> read = lattice::asset::decodeSceneFile(lattice::asset::encodeSceneFile(saved), "Level.lscene");
	ASSERT_TRUE(read.has_value());
	Scene again;
	buildScene(*read, again, types);
	EXPECT_EQ(captureScene(again, types), saved);
	EXPECT_TRUE(warnings.empty());
}

// Opened and saved without the game, then opened with it: nothing is lost.
TEST_F(SceneConversion, ASceneSavedWithoutItsGameKeepsIt)
{
	Scene scene;
	scene.createNode("post").addComponent<Lamp>().power = 5.0f;
	const SceneData saved = captureScene(scene, types);
	ASSERT_EQ(saved.nodes.size(), 1u);

	ComponentTypes engineOnly;
	lattice::scene::registerComponents(engineOnly);
	Scene without;
	buildScene(saved, without, engineOnly);
	ASSERT_EQ(without.root().childCount(), 1u);
	EXPECT_NE(without.root().child(0).getComponent<UnknownComponent>(), nullptr);
	EXPECT_EQ(captureScene(without, engineOnly), saved);
	EXPECT_TRUE(warnings.empty());
}
