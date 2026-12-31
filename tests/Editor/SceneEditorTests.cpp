#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Asset/SceneConversion.h"
#include "Hierarchy.h"
#include "Inspector.h"
#include "Math/MathsGeneral.h"
#include "Platform/Event.h"
#include "Renderer/Light.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/RegisterComponents.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"
#include "SceneEditor.h"
#include "UI/Button.h"
#include "UI/CheckBox.h"
#include "UI/Font.h"
#include "UI/Interface.h"
#include "UI/Menu.h"
#include "UI/NumberField.h"
#include "UI/Stack.h"
#include "UI/TextField.h"
#include "UI/Tree.h"

// ADR-0029, step 11: the changes of a scene, and how they are undone; then the two panels that make them. No window needed.

namespace {
	using lattice::asset::SceneData;
	using lattice::editor::SceneEditor;
	using lattice::math::Quat;
	using lattice::math::toRadians;
	using lattice::math::Vec3;
	using lattice::renderer::Light;
	using lattice::renderer::MeshComponent;
	using lattice::scene::Component;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	lattice::scene::ComponentTypes engineTypes()
	{
		lattice::scene::ComponentTypes types;
		lattice::scene::registerComponents(types);
		lattice::renderer::registerComponents(types);
		return types;
	}

	// car: wheel; lamp, with a Light; something with a component that is not known
	class EditorScene : public testing::Test {
	protected:
		void SetUp() override
		{
			Node& car = scene.createNode("car");
			car.addComponent<Transform>(Vec3(1.0f, 0.0f, 0.0f), Quat::fromAxisAngle(Vec3::UNIT_Y, toRadians(90.0f)));
			scene.createNode("wheel", car).addComponent<Transform>(Vec3(0.0f, 0.0f, 2.0f));
			Node& lamp = scene.createNode("lamp");
			lamp.addComponent<Transform>();
			lamp.addComponent<Light>().setIntensity(100.0f);
			scene.createNode("door").addComponent<lattice::asset::UnknownComponent>(lattice::asset::ComponentData{ "Door", {} });
			lattice::asset::giveIds(scene);
		}

		Node& node(const std::string& name)
		{
			if (Node* const found = scene.root().findChild(name))
				return *found;
			return *scene.root().findChild("car")->findChild(name);
		}
		std::uint64_t id(const std::string& name) { return node(name).id(); }
		SceneData capture() { return lattice::asset::captureScene(scene, types); }

		// Whether undoing a change gives the scene before it, and doing it again the one after, to the last byte. Twice.
		void expectUndoes(const SceneData& before, std::size_t changes = 1)
		{
			const SceneData after = capture();
			EXPECT_NE(after, before);
			for (int i = 0; i < 2; ++i)
			{
				for (std::size_t change = 0; change < changes; ++change)
					editor.undo();
				EXPECT_EQ(capture(), before);
				EXPECT_FALSE(editor.canUndo());
				for (std::size_t change = 0; change < changes; ++change)
					editor.redo();
				EXPECT_EQ(capture(), after);
				EXPECT_FALSE(editor.canRedo());
				EXPECT_TRUE(scene.validate());
			}
		}

		const lattice::scene::ComponentTypes types = engineTypes();
		Scene scene;
		SceneEditor editor{ scene, types };
	};
}

TEST_F(EditorScene, CreatesANode)
{
	const SceneData before = capture();
	const std::uint64_t created = editor.createNode("new", id("car"), Vec3(1.0f, 2.0f, 3.0f));
	EXPECT_EQ(editor.selected(), created);
	ASSERT_NE(editor.selectedNode(), nullptr);
	EXPECT_EQ(editor.selectedNode()->parent(), &node("car"));
	EXPECT_EQ(editor.selectedNode()->transform()->position(), Vec3(1.0f, 2.0f, 3.0f));
	EXPECT_EQ(editor.undoName(), "Create new");
	expectUndoes(before);
	editor.undo();
	EXPECT_EQ(editor.selected(), 0u);
}

TEST_F(EditorScene, DeletesANodeWithAllThatIsBelow)
{
	const SceneData before = capture();
	editor.select(id("car"));
	editor.remove(id("car"));
	EXPECT_EQ(scene.nodeCount(), 3u);
	EXPECT_EQ(editor.selected(), 0u);
	expectUndoes(before);
	editor.undo();
	EXPECT_EQ(node("car").siblingIndex(), 0u);	// at its place, and selected again
	EXPECT_EQ(editor.selectedNode(), &node("car"));
}

// Play: what is changed while the scene runs is forgotten, and what was done before can still be undone.
TEST_F(EditorScene, ATrialIsForgotten)
{
	const SceneData first = capture();
	editor.rename(id("lamp"), "sun");
	editor.markSaved();
	const SceneData before = capture();
	editor.select(id("car"));
	editor.beginTrial();
	EXPECT_TRUE(editor.setField(id("sun"), 1, "intensity", 5.0f));
	editor.remove(id("car"));
	editor.undo();
	editor.undo();
	editor.undo();	// even what was done before
	editor.createNode("new", 0);
	EXPECT_TRUE(editor.isModified());

	// The scene is put back as Play found it, then the changes.
	for (std::size_t i = 0; i < scene.root().childCount(); ++i)
		scene.destroy(scene.root().child(i));
	scene.flushDestroyed();
	lattice::asset::buildScene(before, scene, types);
	editor.endTrial();
	EXPECT_EQ(capture(), before);
	EXPECT_FALSE(editor.isModified());
	EXPECT_EQ(editor.selectedNode(), &node("car"));
	EXPECT_EQ(editor.undoName(), "Rename lamp");
	EXPECT_FALSE(editor.canRedo());
	editor.undo();
	EXPECT_EQ(capture(), first);
}

// A material has its own file: the scene has nothing to save.
TEST_F(EditorScene, AChangeOfSomethingElseDoesNotModifyTheScene)
{
	int value = 2;
	editor.addChange("Change Oak", [&] { value = 1; }, [&] { value = 2; });
	EXPECT_FALSE(editor.isModified());
	EXPECT_EQ(editor.undoName(), "Change Oak");
	editor.undo();
	EXPECT_EQ(value, 1);
	EXPECT_FALSE(editor.isModified());
	editor.redo();
	EXPECT_EQ(value, 2);
	editor.rename(id("lamp"), "sun");
	EXPECT_TRUE(editor.isModified());
	editor.undo();
	EXPECT_FALSE(editor.isModified());
}

// Found after a crash: no undo makes it the one of the file.
TEST_F(EditorScene, ARecoveredSceneIsModified)
{
	editor.markModified();
	EXPECT_TRUE(editor.isModified());
	editor.rename(id("lamp"), "sun");
	editor.undo();
	EXPECT_TRUE(editor.isModified());
	editor.markSaved();
	EXPECT_FALSE(editor.isModified());
}

// Even the component that nobody knows.
TEST_F(EditorScene, DuplicatesANode)
{
	const SceneData before = capture();
	const std::uint64_t first = id("door");
	editor.duplicate(first);
	ASSERT_NE(editor.selectedNode(), nullptr);
	EXPECT_NE(editor.selected(), first);
	EXPECT_EQ(editor.selectedNode()->name(), "door");
	EXPECT_NE(editor.selectedNode()->getComponent<lattice::asset::UnknownComponent>(), nullptr);
	editor.duplicate(id("car"));
	EXPECT_EQ(editor.selectedNode()->siblingIndex(), 1u);	// just after
	EXPECT_EQ(editor.selectedNode()->childCount(), 1u);
	expectUndoes(before, 2);
}

TEST_F(EditorScene, RenamesAndHides)
{
	const SceneData before = capture();
	const std::uint64_t lamp = id("lamp");
	editor.rename(lamp, "bulb");
	editor.rename(lamp, "bulb");	// the same: nothing to undo
	editor.setActive(lamp, false);
	EXPECT_FALSE(node("bulb").activeSelf());
	expectUndoes(before, 2);
}

TEST_F(EditorScene, AMovedNodeStaysWhereItIsInTheWorld)
{
	const SceneData before = capture();
	const Vec3 place = node("wheel").transform()->worldPosition();
	const std::uint64_t wheel = id("wheel");
	editor.move(wheel, 0, 1);
	EXPECT_EQ(scene.findById(wheel)->siblingIndex(), 1u);
	EXPECT_LT(scene.findById(wheel)->transform()->worldPosition().distance(place), 1e-5f);
	expectUndoes(before);
}

TEST_F(EditorScene, ChangesTheOrderOfTheNodes)
{
	const SceneData before = capture();
	editor.move(id("door"), 0, 0);
	EXPECT_EQ(scene.root().child(0).name(), "door");
	expectUndoes(before);
}

TEST_F(EditorScene, ANodeDoesNotGoBelowItself)
{
	editor.move(id("car"), id("wheel"), 0);
	editor.move(id("car"), id("car"), 0);
	editor.move(id("car"), 12345, 0);
	EXPECT_FALSE(editor.canUndo());
	EXPECT_TRUE(scene.validate());
}

TEST_F(EditorScene, AddsAComponentAndWhatItNeeds)
{
	const std::uint64_t empty = editor.createNode("empty", 0, {}, { { "Light", {} } });
	EXPECT_NE(node("empty").transform(), nullptr);	// a Light needs one
	editor.undo();
	editor.redo();
	const SceneData before = capture();
	editor.markSaved();
	editor.addComponent(empty, "MeshComponent");
	EXPECT_NE(node("empty").getComponent<MeshComponent>(), nullptr);
	editor.undo();
	EXPECT_EQ(capture(), before);
	EXPECT_FALSE(editor.isModified());
	editor.addComponent(empty, "Transform");	// one is enough
	editor.addComponent(empty, "Nothing");
	EXPECT_FALSE(editor.isModified());
}

TEST_F(EditorScene, RemovesAComponentUnlessAnotherNeedsIt)
{
	const SceneData before = capture();
	const std::uint64_t lamp = id("lamp");
	editor.removeComponent(lamp, 0);	// the Transform, that the Light needs
	EXPECT_EQ(capture(), before);
	EXPECT_FALSE(editor.canUndo());
	editor.removeComponent(lamp, 1);
	EXPECT_EQ(node("lamp").getComponent<Light>(), nullptr);
	expectUndoes(before);
}

TEST_F(EditorScene, ADragIsOneChange)
{
	const SceneData before = capture();
	const std::uint64_t lamp = id("lamp");
	for (const float value : { 110.0f, 120.0f, 130.0f })
		EXPECT_TRUE(editor.setField(lamp, 1, "intensity", value, false));
	EXPECT_TRUE(editor.setField(lamp, 1, "intensity", 130.0f, true));
	EXPECT_EQ(node("lamp").getComponent<Light>()->intensity(), 130.0f);
	expectUndoes(before);
	EXPECT_TRUE(editor.setField(lamp, 1, "intensity", 140.0f, true));
	editor.undo();
	EXPECT_EQ(node("lamp").getComponent<Light>()->intensity(), 130.0f);	// another change
}

TEST_F(EditorScene, AFieldRefusesWhatItCannotHold)
{
	const std::uint64_t lamp = id("lamp");
	EXPECT_FALSE(editor.setField(lamp, 1, "intensity", std::string("bright")));
	EXPECT_FALSE(editor.setField(lamp, 1, "nothing", 1.0f));
	EXPECT_FALSE(editor.setField(lamp, 9, "intensity", 1.0f));
	EXPECT_FALSE(editor.setField(999, 1, "intensity", 1.0f));
	EXPECT_TRUE(editor.setField(lamp, 1, "intensity", 100.0f));	// as it was
	EXPECT_FALSE(editor.canUndo());
}

// The outer angle pushes the inner one: undoing puts both back.
TEST_F(EditorScene, AFieldThatChangesAnotherIsUndoneWithIt)
{
	Light& light = *node("lamp").getComponent<Light>();
	light.setAngles(toRadians(30.0f), toRadians(40.0f));
	const SceneData before = capture();
	editor.setField(id("lamp"), 1, "outerAngle", toRadians(20.0f));
	EXPECT_NEAR(light.innerAngle(), toRadians(20.0f), 1e-6f);
	expectUndoes(before);
}

TEST_F(EditorScene, AChangeAfterAnUndoForgetsWhatWasUndone)
{
	const std::uint64_t lamp = id("lamp");
	editor.rename(lamp, "a");
	editor.markSaved();
	EXPECT_FALSE(editor.isModified());
	editor.undo();
	EXPECT_TRUE(editor.isModified());
	editor.rename(lamp, "b");
	EXPECT_FALSE(editor.canRedo());
	EXPECT_TRUE(editor.isModified());	// as many changes as in the file, but not the same
	editor.undo();
	EXPECT_TRUE(editor.isModified());
	editor.reset();
	EXPECT_FALSE(editor.canUndo());
	EXPECT_FALSE(editor.isModified());
}

// The nodes are destroyed and made again: the commands before still find them.
TEST_F(EditorScene, OldChangesFindTheNodesThatCameBack)
{
	const SceneData before = capture();
	const std::uint64_t lamp = id("lamp");
	editor.setField(lamp, 1, "intensity", 5.0f);
	editor.addComponent(lamp, "MeshComponent");
	editor.remove(lamp);
	expectUndoes(before, 3);
}

namespace {
	using lattice::platform::MouseButton;
	using lattice::platform::MouseButtonPressed;
	using lattice::platform::MouseButtonReleased;
	using lattice::platform::MouseMoved;

	class EditorPanels : public EditorScene {
	protected:
		void SetUp() override
		{
			EditorScene::SetUp();
			font = lattice::ui::Font::load(LATTICE_ROBOTO);
			ASSERT_TRUE(font.has_value());
			auto& row = interface.root().addChild<lattice::ui::Row>();
			menu = &interface.root().addChild<lattice::ui::Menu>(*font);
			hierarchy = &row.addChild<lattice::editor::Hierarchy>(*font, editor, *menu);
			inspector = &row.addChild<lattice::editor::Inspector>(*font, editor, *menu,
				[](lattice::scene::FieldAsset) { return std::vector<std::string>{ "Shapes:Cube", "Shapes:Sphere" }; });
			inspector->setFilling(true);
			frame();
		}
		void frame()
		{
			hierarchy->update();
			inspector->update();
			interface.arrange({ 600.0f, 1'000.0f });
		}
		void down(float x, float y)
		{
			interface.handle(MouseMoved{ x, y });
			interface.handle(MouseButtonPressed{ MouseButton::Left });
		}
		void up(float x, float y)
		{
			interface.handle(MouseMoved{ x, y });
			interface.handle(MouseButtonReleased{ MouseButton::Left });
			frame();
		}
		void click(const lattice::ui::Rect& place)
		{
			down(place.x + 5.0f, place.y + place.height / 2.0f);
			up(place.x + 5.0f, place.y + place.height / 2.0f);
		}
		// The widget number index of a row, after its name.
		template<typename T>
		T& value(std::size_t component, std::string_view field, std::size_t index = 0)
		{
			return dynamic_cast<T&>(*inspector->row(component, field)->children().at(index + 1));
		}

		std::optional<lattice::ui::Font> font;
		lattice::ui::Interface interface;
		lattice::ui::Menu* menu = nullptr;
		lattice::editor::Hierarchy* hierarchy = nullptr;
		lattice::editor::Inspector* inspector = nullptr;
	};
}

TEST_F(EditorPanels, TheHierarchyFollowsTheScene)
{
	EXPECT_EQ(hierarchy->tree().items().size(), 4u);
	EXPECT_EQ(hierarchy->tree().items()[1].text, "wheel");
	EXPECT_EQ(hierarchy->tree().items()[1].depth, 1u);
	editor.setActive(id("car"), false);
	editor.createNode("new", 0);
	frame();
	EXPECT_EQ(hierarchy->tree().items().size(), 5u);
	EXPECT_TRUE(hierarchy->tree().items()[1].isDim);	// hidden with its parent
	EXPECT_EQ(hierarchy->tree().selected(), std::optional(editor.selected()));
}

TEST_F(EditorPanels, AClickInTheHierarchyFillsTheInspector)
{
	EXPECT_EQ(inspector->row(1, "intensity"), nullptr);
	click(hierarchy->tree().lineRect(2));
	EXPECT_EQ(editor.selected(), id("lamp"));
	ASSERT_NE(inspector->row(1, "intensity"), nullptr);
	EXPECT_EQ(value<lattice::ui::NumberField>(1, "intensity").value(), 100.0);
}

TEST_F(EditorPanels, DraggingANodeOverAnotherMovesIt)
{
	const lattice::ui::Rect from = hierarchy->tree().lineRect(2);	// the lamp
	const lattice::ui::Rect to = hierarchy->tree().lineRect(0);
	down(60.0f, from.y + 5.0f);
	up(60.0f, to.y + to.height / 2.0f);
	EXPECT_NE(node("car").findChild("lamp"), nullptr);
	EXPECT_EQ(hierarchy->tree().items()[2].depth, 1u);

	// After the door, which is now the second of the root.
	const lattice::ui::Rect car = hierarchy->tree().lineRect(0);
	const lattice::ui::Rect door = hierarchy->tree().lineRect(3);
	down(60.0f, car.y + 5.0f);
	up(60.0f, door.y + door.height - 1.0f);
	EXPECT_EQ(scene.root().child(1).name(), "car");
}

TEST_F(EditorPanels, DraggingANumberChangesTheLamp)
{
	editor.select(id("lamp"));
	frame();
	const lattice::ui::Rect place = value<lattice::ui::NumberField>(1, "intensity").rect();
	down(place.x + 10.0f, place.y + 5.0f);
	interface.handle(MouseMoved{ place.x + 30.0f, place.y + 5.0f });
	frame();
	EXPECT_NEAR(node("lamp").getComponent<Light>()->intensity(), 110.0f, 1e-3f);
	up(place.x + 50.0f, place.y + 5.0f);
	EXPECT_NEAR(node("lamp").getComponent<Light>()->intensity(), 120.0f, 1e-3f);
	editor.undo();
	frame();
	EXPECT_EQ(node("lamp").getComponent<Light>()->intensity(), 100.0f);
	EXPECT_EQ(value<lattice::ui::NumberField>(1, "intensity").value(), 100.0);
	EXPECT_FALSE(editor.canUndo());
}

TEST_F(EditorPanels, AVectorChangesOneNumberAtATime)
{
	editor.select(id("car"));
	frame();
	const lattice::ui::Rect place = value<lattice::ui::NumberField>(0, "position", 1).rect();
	down(place.x + 5.0f, place.y + 5.0f);
	up(place.x + 105.0f, place.y + 5.0f);
	const Vec3 position = node("car").transform()->position();
	EXPECT_FLOAT_EQ(position.x, 1.0f);
	EXPECT_NEAR(position.y, 1.0f, 1e-4f);
	EXPECT_FLOAT_EQ(position.z, 0.0f);
}

TEST_F(EditorPanels, ARotationIsInDegreesAndGoesOnPastAQuarterTurn)
{
	editor.select(id("car"));
	frame();
	EXPECT_NEAR(value<lattice::ui::NumberField>(0, "rotation", 1).value(), 90.0, 1e-3);
	const lattice::ui::Rect pitch = value<lattice::ui::NumberField>(0, "rotation", 0).rect();
	down(pitch.x + 5.0f, pitch.y + 5.0f);
	for (int pixels = 10; pixels <= 240; pixels += 10)
	{
		interface.handle(MouseMoved{ pitch.x + 5.0f + static_cast<float>(pixels), pitch.y + 5.0f });
		frame();
	}
	up(pitch.x + 245.0f, pitch.y + 5.0f);
	EXPECT_NEAR(value<lattice::ui::NumberField>(0, "rotation", 0).value(), 120.0, 1e-3);	// and not 60 with the two others turned
	EXPECT_NEAR(value<lattice::ui::NumberField>(0, "rotation", 1).value(), 90.0, 1e-3);
}

TEST_F(EditorPanels, AChoiceOpensAMenu)
{
	editor.select(id("lamp"));
	frame();
	EXPECT_EQ(value<lattice::ui::Button>(1, "type").text(), "Directional");
	click(value<lattice::ui::Button>(1, "type").rect());
	ASSERT_TRUE(menu->isOpen());
	EXPECT_EQ(menu->lines(), (std::vector<std::string>{ "Directional", "Point", "Spot" }));
	click(menu->lineRect(2));
	EXPECT_EQ(node("lamp").getComponent<Light>()->type(), lattice::renderer::LightType::Spot);
	EXPECT_EQ(value<lattice::ui::Button>(1, "type").text(), "Spot");
}

TEST_F(EditorPanels, AMeshIsChosenAmongTheAssets)
{
	const std::uint64_t cube = editor.createNode("cube", 0, {}, { { "Transform", {} }, { "MeshComponent", {} } });
	frame();
	ASSERT_NE(inspector->row(1, "mesh"), nullptr);
	click(value<lattice::ui::Button>(1, "mesh", 1).rect());
	click(menu->lineRect(2));
	EXPECT_EQ(scene.findById(cube)->getComponent<MeshComponent>()->meshName(), "Shapes:Sphere");
	EXPECT_EQ(value<lattice::ui::TextField>(1, "mesh").text(), "Shapes:Sphere");
	click(value<lattice::ui::CheckBox>(1, "castsShadows").rect());
	EXPECT_FALSE(scene.findById(cube)->getComponent<MeshComponent>()->castsShadows());
}

TEST_F(EditorPanels, AComponentThatIsNotKnownIsShown)
{
	editor.select(id("door"));
	frame();
	editor.setActive(id("door"), false);
	frame();
	EXPECT_EQ(node("door").getComponent<lattice::asset::UnknownComponent>()->data().type, "Door");
}

TEST(EditorInspector, TheNamesAreReadable)
{
	EXPECT_EQ(lattice::editor::Inspector::label("fieldOfView"), "Field of view");
	EXPECT_EQ(lattice::editor::Inspector::label("mesh"), "Mesh");
	EXPECT_EQ(lattice::editor::Inspector::label(""), "");
}
