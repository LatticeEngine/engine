#include <gtest/gtest.h>

#include <string>
#include <tuple>

#include "Scene/Component.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0029, section 3: a component made from its name, as a scene file and the editor will do.

namespace {
	using lattice::scene::Component;
	using lattice::scene::ComponentType;
	using lattice::scene::ComponentTypes;
	using lattice::scene::Field;
	using lattice::scene::Fields;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	class Door final : public Component {
	public:
		using Requires = std::tuple<Transform>;

		void onAttach() override { attached = true; }
		void describe(Fields& fields) override
		{
			fields.add("open", open, [this](bool value) { open = value; });
		}

		bool open = false;
		bool attached = false;
	};

	class Key final : public Component {};
	class Unknown final : public Component {};
}

TEST(SceneComponentTypes, IsEmptyAtFirst)
{
	const ComponentTypes types;
	EXPECT_TRUE(types.all().empty());
	EXPECT_EQ(types.find("Door"), nullptr);
}

TEST(SceneComponentTypes, KeepsTheOrder)
{
	ComponentTypes types;
	types.add<Key>("Key");
	types.add<Door>("Door");
	ASSERT_EQ(types.all().size(), 2u);
	EXPECT_EQ(types.all()[0].name, "Key");
	EXPECT_EQ(types.all()[1].name, "Door");
}

TEST(SceneComponentTypes, FindsATypeByItsName)
{
	ComponentTypes types;
	types.add<Key>("Key");
	types.add<Door>("Door");
	const ComponentType* found = types.find("Door");
	ASSERT_NE(found, nullptr);
	EXPECT_EQ(found->name, "Door");
	EXPECT_EQ(types.find("door"), nullptr);
	EXPECT_EQ(types.find("Doo"), nullptr);
	EXPECT_EQ(types.find(""), nullptr);
}

TEST(SceneComponentTypes, FindsTheTypeOfAComponent)
{
	ComponentTypes types;
	types.add<Key>("Key");
	types.add<Door>("Door");
	const Door door;
	const Component& component = door;	// its class is no longer visible
	const ComponentType* found = types.find(component);
	ASSERT_NE(found, nullptr);
	EXPECT_EQ(found->name, "Door");
	EXPECT_EQ(types.find(Unknown()), nullptr);
}

TEST(SceneComponentTypes, MakesAComponentFromItsName)
{
	ComponentTypes types;
	types.add<Door>("Door");
	Scene scene;
	Node& node = scene.createNode("house");
	const ComponentType* type = types.find("Door");
	ASSERT_NE(type, nullptr);
	Component& component = type->addTo(node);

	const Door* door = node.getComponent<Door>();
	ASSERT_NE(door, nullptr);
	EXPECT_EQ(&component, door);
	EXPECT_EQ(&component.node(), &node);
	EXPECT_TRUE(door->attached);				// as with addComponent
	EXPECT_NE(node.transform(), nullptr);		// what it requires came with it
}

// All of step 3 together: a name, a field, a value. Nothing here needs the class.
TEST(SceneComponentTypes, AComponentIsMadeAndFilledFromTexts)
{
	ComponentTypes types;
	types.add<Door>("Door");
	Scene scene;
	Node& node = scene.createNode("house");
	const ComponentType* type = types.find("Door");
	ASSERT_NE(type, nullptr);
	Fields fields;
	type->addTo(node).describe(fields);
	const Field* open = fields.find("open");
	ASSERT_NE(open, nullptr);
	EXPECT_TRUE(open->write(true));
	EXPECT_TRUE(node.getComponent<Door>()->open);
}

TEST(SceneComponentTypes, TheModuleGivesTransform)
{
	ComponentTypes types;
	lattice::scene::registerComponents(types);
	ASSERT_EQ(types.all().size(), 1u);
	EXPECT_EQ(types.all()[0].name, "Transform");
}

TEST(SceneComponentTypes, ASummaryNamesTheFields)
{
	ComponentTypes types;
	types.add<Transform>("Transform");
	types.add<Door>("Door");
	types.add<Key>("Key");
	ASSERT_EQ(types.all().size(), 3u);
	EXPECT_EQ(lattice::scene::summary(types.all()[0]), "Transform: position, rotation, scale, interpolated");
	EXPECT_EQ(lattice::scene::summary(types.all()[1]), "Door: open");
	EXPECT_EQ(lattice::scene::summary(types.all()[2]), "Key");	// it has none
}
