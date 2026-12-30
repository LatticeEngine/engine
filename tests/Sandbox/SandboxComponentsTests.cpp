#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "Asset/SceneConversion.h"
#include "Asset/SceneFile.h"
#include "Math/Vector.h"
#include "Platform/Event.h"
#include "Platform/Input.h"
#include "SandboxComponents.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0029, section 3: the components of the sandbox, which a scene file can hold.

namespace {
	using lattice::math::Vec3;
	using lattice::platform::Input;
	using lattice::scene::Component;
	using lattice::scene::ComponentType;
	using lattice::scene::ComponentTypes;
	using lattice::scene::Field;
	using lattice::scene::Fields;
	using lattice::scene::Node;
	using lattice::scene::Scene;

	ComponentTypes allTypes()
	{
		ComponentTypes types;
		lattice::scene::registerComponents(types);
		sandbox::registerComponents(types);
		return types;
	}

	std::vector<std::string> fieldNames(Component& component)
	{
		Fields fields;
		component.describe(fields);
		std::vector<std::string> names;
		for (const Field& field : fields.all())
			names.push_back(field.name());
		return names;
	}

	bool isFinite(const Vec3& value) { return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z); }

	// The place of a point of the node: it changes with its position and its rotation.
	Vec3 place(const Node& node) { return node.transform()->worldMatrix().transformPoint(Vec3(1.0f, 2.0f, 3.0f)); }
}

TEST(SandboxComponents, EachOneGivesItsSettings)
{
	const std::vector<std::pair<std::string, std::vector<std::string>>> expected = {
		{ "Spin", { "period", "angle" } },
		{ "Roll", { "period", "angle" } },
		{ "GoAround", { "period", "angle", "center", "radiusX", "radiusZ" } },
		{ "Drive", { "period", "angle", "radius" } },
		{ "Sweep", { "period", "angle", "pitch", "yaw", "width" } },
		{ "Orbit", { "yaw", "pitch", "distance" } },
	};
	const ComponentTypes types = allTypes();
	EXPECT_EQ(types.all().size(), expected.size() + 1);	// and Transform
	Scene scene;
	for (const auto& [name, fields] : expected) {
		SCOPED_TRACE(name);
		const ComponentType* type = types.find(name);
		ASSERT_NE(type, nullptr);
		EXPECT_EQ(fieldNames(type->addTo(scene.createNode(name))), fields);
	}
}

// Saved in the middle of its movement, a scene goes on from there.
TEST(SandboxComponents, ASavedSceneGoesOnFromWhereItWas)
{
	const ComponentTypes types = allTypes();
	Scene scene;
	scene.createNode("crate").addComponent<sandbox::Spin>(12.0f);
	scene.createNode("wheel").addComponent<sandbox::Roll>(3.0f);
	scene.createNode("bulb").addComponent<sandbox::GoAround>(10.0f, Vec3(0.0f, 1.6f, 0.2f), 2.2f, 1.6f);
	scene.createNode("car").addComponent<sandbox::Drive>(24.0f, 4.4f);
	scene.createNode("torch").addComponent<sandbox::Sweep>(8.0f, 0.3f, 0.9f, 0.4f);
	scene.createNode("camera").addComponent<sandbox::Orbit>();
	const auto run = [](Scene& moved) {
		for (int i = 0; i < 40; ++i)
			moved.fixedUpdate(0.02f);
		moved.update(0.5f);
	};
	run(scene);

	const auto file = lattice::asset::decodeSceneFile(lattice::asset::encodeSceneFile(lattice::asset::captureScene(scene, types)), "Sandbox.lscene");
	ASSERT_TRUE(file.has_value());
	Scene opened;
	lattice::asset::buildScene(*file, opened, types);
	run(scene);
	run(opened);
	for (const char* name : { "crate", "wheel", "bulb", "car", "torch", "camera" }) {
		SCOPED_TRACE(name);
		const Node* node = opened.root().findChild(name);
		ASSERT_NE(node, nullptr);
		EXPECT_LT((place(*node) - place(*scene.root().findChild(name))).length(), 0.001f);
	}
}

// A file can say anything: a period of 0 must not divide.
TEST(SandboxComponents, NoNumberBreaksAMovement)
{
	const ComponentTypes types = allTypes();
	for (const char* name : { "Spin", "Roll", "GoAround", "Drive", "Sweep", "Orbit" })
		for (const float wrong : { 0.0f, -1'000.0f, 1'000.0f }) {
			SCOPED_TRACE(name);
			Scene scene;
			Node& node = scene.createNode(name);
			Component& component = types.find(name)->addTo(node);
			Fields fields;
			component.describe(fields);
			for (const Field& field : fields.all())
				if (std::holds_alternative<float>(field.value())) {
					EXPECT_TRUE(field.write(wrong));
					EXPECT_FALSE(field.write(std::numeric_limits<float>::infinity()));
				}
			scene.fixedUpdate(0.02f);
			scene.update(0.02f);
			EXPECT_TRUE(isFinite(place(node))) << wrong;
		}
}

TEST(SandboxComponents, TheCameraFollowsTheMouseOfItsScene)
{
	using namespace lattice::platform;
	Input input;
	Scene scene;
	scene.addSystem(input);
	Node& camera = scene.createNode("camera");
	camera.addComponent<sandbox::Orbit>();
	scene.update(0.0f);
	const float distance = (camera.transform()->position() - Vec3(0.0f, 0.5f, 0.0f)).length();
	const Vec3 before = place(camera);

	input.beginFrame();
	input.apply(MouseMoved{ 100.0f, 100.0f });
	input.apply(MouseButtonPressed{ MouseButton::Left });
	input.apply(MouseMoved{ 300.0f, 100.0f });
	scene.update(0.0f);
	EXPECT_GT((place(camera) - before).length(), 0.1f);

	input.beginFrame();
	input.apply(MouseWheel{ 1.0f });
	scene.update(0.0f);
	EXPECT_NEAR((camera.transform()->position() - Vec3(0.0f, 0.5f, 0.0f)).length(), distance * 0.9f, 0.001f);
}

TEST(SandboxComponents, WithoutAMouseTheCameraTurnsByItself)
{
	Scene scene;
	Node& camera = scene.createNode("camera");
	camera.addComponent<sandbox::Orbit>();
	scene.update(0.0f);
	const Vec3 before = place(camera);
	scene.update(1.0f);
	EXPECT_GT((place(camera) - before).length(), 0.1f);
}
