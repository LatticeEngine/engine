#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "Asset/MaterialFile.h"
#include "Asset/SceneConversion.h"
#include "Asset/SceneFile.h"
#include "DemoScene.h"
#include "Math/Vector.h"
#include "Renderer/Camera.h"
#include "Renderer/Light.h"
#include "Renderer/MeshComponent.h"
#include "SandboxComponents.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0029, step 5: the sandbox opens its scene from a file.

namespace {
	using lattice::asset::MaterialData;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::MeshComponent;
	using lattice::scene::Node;
	using lattice::scene::Scene;

	const std::filesystem::path kAssets = LATTICE_SANDBOX_ASSETS;

	std::vector<std::string> materialNames()
	{
		std::vector<std::string> names = { "Floor", "Crate", "Bulb", "Torch" };
		for (const char* number : { "1", "2", "3", "4", "5" }) {
			names.push_back(std::string("Plastic") + number);
			names.push_back(std::string("Gold") + number);
		}
		return names;
	}

	// An empty folder of its own, gone at the end.
	class DemoMaterials : public ::testing::Test {
	protected:
		void SetUp() override
		{
			folder = std::filesystem::path(::testing::TempDir()) / "DemoMaterials";
			std::filesystem::remove_all(folder);
			std::filesystem::create_directories(folder);
		}
		void TearDown() override { std::filesystem::remove_all(folder); }

		std::optional<MaterialData> load(const std::string& name) { return lattice::asset::loadMaterialFile(folder / (name + ".lmaterial")); }

		std::filesystem::path folder;
	};

	template<typename T>
	T valueOf(const MaterialData& material, std::string_view name)
	{
		for (const lattice::asset::FieldData& value : material.values)
			if (value.name == name && std::holds_alternative<T>(value.value))
				return std::get<T>(value.value);
		ADD_FAILURE() << "no value " << name << " of this type";
		return {};
	}

	void visit(Node& node, const auto& function)
	{
		for (std::size_t i = 0; i < node.childCount(); ++i) {
			function(node.child(i));
			visit(node.child(i), function);
		}
	}
}

TEST_F(DemoMaterials, EachOneHasItsFile)
{
	ASSERT_TRUE(sandbox::writeDemoMaterials(folder));
	std::set<std::string> written;
	for (const auto& entry : std::filesystem::directory_iterator(folder))
		written.insert(entry.path().filename().string());
	std::set<std::string> expected;
	for (const std::string& name : materialNames())
		expected.insert(name + ".lmaterial");
	EXPECT_EQ(written, expected);
}

TEST_F(DemoMaterials, TheFloorHasItsOwnSurface)
{
	ASSERT_TRUE(sandbox::writeDemoMaterials(folder));
	const std::optional<MaterialData> floor = load("Floor");
	ASSERT_TRUE(floor.has_value());
	EXPECT_EQ(floor->surface, "Floor");
	EXPECT_FLOAT_EQ(valueOf<float>(*floor, "tiles"), 16.0f);
	EXPECT_FLOAT_EQ(valueOf<float>(*floor, "tileRoughness"), 0.35f);
	EXPECT_NEAR(valueOf<Vec3>(*floor, "tileColor").x, 0.342f, 0.001f);	// 0.62 on screen
	EXPECT_NEAR(valueOf<Vec3>(*floor, "jointColor").x, 0.051f, 0.001f);
	ASSERT_EQ(floor->images.size(), 1u);
	EXPECT_EQ(floor->images[0], (lattice::asset::MaterialImage{ "tileNormals", "TileNormals.png", false }));	// directions, not colours
}

TEST_F(DemoMaterials, TheCrateShowsItsImage)
{
	ASSERT_TRUE(sandbox::writeDemoMaterials(folder));
	const std::optional<MaterialData> crate = load("Crate");
	ASSERT_TRUE(crate.has_value());
	EXPECT_EQ(crate->surface, "Standard");
	EXPECT_EQ(valueOf<Vec4>(*crate, "baseColor"), Vec4(1.0f, 1.0f, 1.0f, 1.0f));	// the image as it is
	EXPECT_FLOAT_EQ(valueOf<float>(*crate, "roughness"), 0.7f);
	ASSERT_EQ(crate->images.size(), 1u);
	EXPECT_EQ(crate->images[0], (lattice::asset::MaterialImage{ "baseColorMap", "Crate.png", true }));
}

TEST_F(DemoMaterials, TheBulbGivesOutLight)
{
	ASSERT_TRUE(sandbox::writeDemoMaterials(folder));
	const std::optional<MaterialData> bulb = load("Bulb");
	ASSERT_TRUE(bulb.has_value());
	EXPECT_FLOAT_EQ(valueOf<Vec3>(*bulb, "emissive").x, 8000.0f);
}

TEST_F(DemoMaterials, TheSpheresGoFromPolishedToMatte)
{
	ASSERT_TRUE(sandbox::writeDemoMaterials(folder));
	for (int i = 0; i < 5; ++i) {
		SCOPED_TRACE(i);
		const std::optional<MaterialData> plastic = load("Plastic" + std::to_string(i + 1));
		const std::optional<MaterialData> gold = load("Gold" + std::to_string(i + 1));
		ASSERT_TRUE(plastic.has_value() && gold.has_value());
		const float roughness = 0.15f + 0.15f * static_cast<float>(i);
		EXPECT_FLOAT_EQ(valueOf<float>(*plastic, "roughness"), roughness);
		EXPECT_FLOAT_EQ(valueOf<float>(*gold, "roughness"), roughness);
		EXPECT_FLOAT_EQ(valueOf<float>(*plastic, "metallic"), 0.0f);
		EXPECT_FLOAT_EQ(valueOf<float>(*gold, "metallic"), 1.0f);
	}
}

TEST_F(DemoMaterials, AFolderThatDoesNotExistIsRefused)
{
	EXPECT_FALSE(sandbox::writeDemoMaterials(folder / "no such folder"));
}

// The files of src/Sandbox/Assets, those that the program opens.
TEST(DemoScene, IsOpened)
{
	Scene scene;
	ASSERT_TRUE(sandbox::openDemo(scene, kAssets / sandbox::kDemoFile));

	std::map<std::string, int> count;
	for (std::size_t i = 0; i < scene.root().childCount(); ++i)
		++count[scene.root().child(i).name()];
	const std::map<std::string, int> expected = { { "camera", 1 }, { "floor", 1 }, { "crate", 1 }, { "sphere", 10 }, { "Car", 1 },
		{ "Spot", 1 }, { "Fern", 1 }, { "sky", 1 }, { "sun", 1 }, { "bulb", 1 }, { "torch", 1 } };
	EXPECT_EQ(count, expected);
	visit(scene.root(), [](Node& node) {
		EXPECT_EQ(node.getComponent<lattice::asset::UnknownComponent>(), nullptr) << node.name();
	});
}

TEST(DemoScene, HasWhatTheProgramLooksFor)
{
	Scene scene;
	ASSERT_TRUE(sandbox::openDemo(scene, kAssets / sandbox::kDemoFile));
	const Node* camera = scene.root().findChild("camera");
	ASSERT_NE(camera, nullptr);
	EXPECT_NE(camera->getComponent<lattice::renderer::Camera>(), nullptr);
	EXPECT_NE(camera->getComponent<sandbox::Orbit>(), nullptr);
	for (const char* name : { "sun", "bulb", "torch" }) {
		const Node* light = scene.root().findChild(name);
		ASSERT_NE(light, nullptr) << name;
		EXPECT_NE(light->getComponent<lattice::renderer::Light>(), nullptr) << name;
	}
	int rolling = 0;
	visit(scene.root(), [&](Node& node) { rolling += node.getComponent<sandbox::Roll>() != nullptr; });
	EXPECT_EQ(rolling, 4);
}

// A mesh or a material that is not named would be lost, and one without its file would be a checkerboard.
TEST(DemoScene, EveryNameHasItsFile)
{
	Scene scene;
	ASSERT_TRUE(sandbox::openDemo(scene, kAssets / sandbox::kDemoFile));
	int meshes = 0;
	visit(scene.root(), [&](Node& node) {
		for (const MeshComponent* component : node.getComponents<MeshComponent>()) {
			++meshes;
			const std::string mesh = component->meshName();
			const std::string material = component->materialName();
			EXPECT_TRUE(mesh.starts_with("Shapes:") || mesh.find(".lmotif:") != std::string::npos) << node.name() << ": " << mesh;
			if (material.ends_with(".lmaterial")) {
				EXPECT_TRUE(lattice::asset::loadMaterialFile(kAssets / material).has_value()) << node.name() << ": " << material;
			}
			else {
				EXPECT_NE(material.find(".lmotif:"), std::string::npos) << node.name() << ": " << material;
			}
		}
	});
	EXPECT_GT(meshes, 14);	// the floor, the crate, ten spheres, the bulb, the torch, and the models
}

TEST(DemoScene, AFileThatIsMissingAddsNothing)
{
	Scene scene;
	EXPECT_FALSE(sandbox::openDemo(scene, std::filesystem::path(::testing::TempDir()) / "Gone.lscene"));
	EXPECT_EQ(scene.root().childCount(), 0u);
}
