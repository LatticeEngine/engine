#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <system_error>
#include <vector>

#include "Asset/AssetManager.h"
#include "Asset/MaterialFile.h"
#include "Asset/Motif.h"
#include "Asset/MotifFile.h"
#include "Asset/SceneConversion.h"
#include "Asset/SceneFile.h"
#include "AssetTool/ImageCompression.h"
#include "Engine/Application.h"
#include "Logging/Logger.h"
#include "Image/Image.h"
#include "RHI/CommandList.h"
#include "RHI/Readback.h"
#include "RHI/Texture.h"
#include "Renderer/AssetSource.h"
#include "Renderer/Camera.h"
#include "Renderer/Light.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/RegisterComponents.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"
#include "Support/DeviceTest.h"
#include "../Image/ImageFiles.h"

// ADR-0026, sections 1 and 8: motifs loaded from files, and copied into a scene.

namespace {
	using lattice::tests::DeviceTest;
	using lattice::Logger;
	using lattice::asset::AssetManager;
	using lattice::asset::Motif;
	using lattice::asset::MotifData;
	using lattice::asset::MotifMaterial;
	using lattice::asset::MotifTexture;
	using lattice::asset::MotifRef;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::MaterialHandle;
	using lattice::renderer::MeshComponent;
	using lattice::renderer::MeshHandle;
	using lattice::renderer::Renderer;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	class GpuAssetManager : public DeviceTest {
	protected:
		void SetUp() override
		{
			DeviceTest::SetUp();
			if (list == nullptr)
				return;
			std::string name = testing::UnitTest::GetInstance()->current_test_info()->name();
			std::replace(name.begin(), name.end(), '/', ' ');	// "Test/D3D12": one folder, not two
			folder = std::filesystem::path(testing::TempDir()) / "lattice assets" / name;
			std::filesystem::create_directories(folder);
			renderer = std::make_unique<Renderer>(*device);
			assets = std::make_unique<AssetManager>(*device, *renderer, folder);
			scene = std::make_unique<Scene>();
			scene->addSystem(*renderer);
			scene->addSystem<lattice::renderer::AssetSource>(*assets);
			write("Car.lmotif", car());
		}

		void TearDown() override
		{
			scene.reset();
			assets.reset();
			renderer.reset();
			std::error_code ignored;
			if (!folder.empty())
				std::filesystem::remove_all(folder, ignored);
			DeviceTest::TearDown();
		}

		// A body of two materials, and two wheels that share a mesh, on an axle that shows nothing.
		static MotifData car()
		{
			MotifData motif;
			motif.meshes = { { "Body", { { lattice::renderer::makeCube(2.0f) }, { lattice::renderer::makeCube(1.0f) } } }, { "Wheel", { { lattice::renderer::makeSphere(0.5f) } } } };
			motif.nodes = {
				{ .name = "Body", .mesh = 0, .position = Vec3(0.0f, 1.0f, 0.0f) },
				{ .name = "Axle", .parent = 0, .position = Vec3(0.0f, -1.0f, 2.0f), .scale = Vec3(2.0f, 1.0f, 1.0f) },
				{ .name = "Left", .parent = 1, .mesh = 1, .position = Vec3(-1.0f, 0.0f, 0.0f), .rotation = Quat(0.0f, 1.0f, 0.0f, 0.0f) },
				{ .name = "Right", .parent = 1, .mesh = 1, .position = Vec3(1.0f, 0.0f, 0.0f) },
			};
			return motif;
		}

		void write(const char* name, const MotifData& motif) const
		{
			const std::vector<std::byte> bytes = lattice::asset::encodeMotifFile(motif);
			std::ofstream file(folder / name, std::ios::binary);
			file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		}

		void writeMaterial(const char* name, const lattice::asset::MaterialData& material) const
		{
			ASSERT_TRUE(lattice::asset::saveMaterialFile(folder / name, material));
		}

		// An image of one pixel: red 255, green 128, blue 0.
		void writeImage(const char* name) const
		{
			std::ofstream file(folder / name, std::ios::binary);
			file.write(reinterpret_cast<const char*>(lattice::tests::kPng16.data()), static_cast<std::streamsize>(lattice::tests::kPng16.size()));
		}

		// One error, that says what; then it is forgotten.
		void expectError(std::string_view what)
		{
			Logger::getInstance().flush();
			ASSERT_EQ(errors.size(), 1u);
			EXPECT_NE(errors[0].find(what), std::string::npos) << errors[0];
			errors.clear();
		}

		// An image of 4 x 4 pixels, all the same, as the tool writes it.
		static MotifTexture flatTexture(const std::array<int, 3>& color, bool isColor = false, bool isNormal = false)
		{
			lattice::image::Image image{ 4, 4, isColor ? lattice::image::ColorSpace::Srgb : lattice::image::ColorSpace::Linear, { {} } };
			for (int i = 0; i < 16; ++i)
				for (const int channel : { color[0], color[1], color[2], 255 })
					image.levels[0].push_back(static_cast<std::byte>(channel));
			MotifTexture texture = lattice::assettool::compressImage(image, isNormal ? lattice::assettool::ImageContent::Normals : lattice::assettool::ImageContent::Values);
			texture.name = "Flat";
			return texture;
		}

		// A cube of one material, whose images are textures.
		static MotifData cube(const MotifMaterial& material, std::vector<MotifTexture> textures)
		{
			MotifData motif;
			motif.meshes = { { "Cube", { { lattice::renderer::makeCube(1.0f), 0 } } } };
			motif.nodes = { { .name = "Cube", .mesh = 0 } };
			motif.materials = { material };
			motif.textures = std::move(textures);
			return motif;
		}

		// The light that comes from the middle of the image, before the tone mapping.
		Vec3 drawMiddle()
		{
			constexpr std::uint32_t kSize = 16;
			scene->update(0.02f);
			renderer->updateBoxes(*scene);
			lattice::rhi::TextureDesc desc;
			desc.usage = lattice::rhi::TextureUsage::RenderTarget;
			desc.format = lattice::rhi::Format::RGBA8UnormSrgb;
			desc.width = kSize;
			desc.height = kSize;
			const lattice::rhi::TextureHandle target = device->createTexture(desc);
			desc.usage = lattice::rhi::TextureUsage::DepthTarget;
			desc.format = lattice::rhi::Format::D32Float;
			const lattice::rhi::TextureHandle depth = device->createTexture(desc);
			device->beginFrame();
			list->begin();
			renderer->render(*list, { target, depth, kSize, kSize });
			using lattice::rhi::ResourceState;
			list->barrier(renderer->sceneTexture(), ResourceState::RenderTarget, ResourceState::CopySource);
			const lattice::rhi::ReadbackHandle readback = list->readTexture(renderer->sceneTexture());
			list->barrier(renderer->sceneTexture(), ResourceState::CopySource, ResourceState::RenderTarget);
			list->end();
			device->submit(*list);
			device->endFrame();
			device->waitIdle();
			device->destroy(target);
			device->destroy(depth);
			const std::optional<lattice::rhi::ReadbackData> data = device->takeReadback(readback);
			if (!data)
				return Vec3(-1.0f, -1.0f, -1.0f);
			std::array<std::uint16_t, 3> half{};
			std::memcpy(half.data(), data->pixels.data() + (kSize / 2 * kSize + kSize / 2) * 8, sizeof(half));
			const auto toFloat = [](std::uint16_t value) { return std::ldexp(static_cast<float>((value & 0x3FF) | ((value >> 10) != 0 ? 0x400 : 0)), std::max(value >> 10, 1) - 25); };
			return Vec3(toFloat(half[0]), toFloat(half[1]), toFloat(half[2]));
		}

		// What the main loop does at the end of a frame.
		void endFrame()
		{
			scene->update(0.02f);
			assets->collectUnused();
		}

		static Node& wheelOf(Node& car, const char* name) { return *car.findChild("Body")->findChild("Axle")->findChild(name); }

		std::filesystem::path folder;
		std::unique_ptr<Renderer> renderer;
		std::unique_ptr<AssetManager> assets;
		std::unique_ptr<Scene> scene;
	};
}

// --- instantiate ---

TEST_P(GpuAssetManager, AnInstanceIsTheTreeOfTheMotif)
{
	const MotifRef motif = assets->loadMotif("Car.lmotif");
	ASSERT_NE(motif, nullptr);
	EXPECT_EQ(motif->name(), "Car");
	EXPECT_EQ(motif->nodes().size(), 4u);

	Node& car = motif->instantiate(*scene);
	EXPECT_EQ(car.name(), "Car");
	EXPECT_EQ(car.parent(), &scene->root());
	EXPECT_EQ(scene->nodeCount(), 1u + 5u);
	EXPECT_TRUE(scene->validate());
	ASSERT_EQ(car.childCount(), 1u);
	Node& body = car.child(0);
	EXPECT_EQ(body.name(), "Body");
	EXPECT_EQ(body.getComponents<MeshComponent>().size(), 2u);	// one per material
	Node& axle = body.child(0);
	EXPECT_EQ(axle.getComponent<MeshComponent>(), nullptr);
	Node& left = wheelOf(car, "Left");
	EXPECT_EQ(left.transform()->rotation(), Quat(0.0f, 1.0f, 0.0f, 0.0f));
	const MeshHandle wheel = left.getComponent<MeshComponent>()->mesh();
	EXPECT_NE(renderer->mesh(wheel), nullptr);
	EXPECT_EQ(wheel, wheelOf(car, "Right").getComponent<MeshComponent>()->mesh());

	// Moving the car moves its wheels, through the scale of the axle.
	car.transform()->setPosition(Vec3(10.0f, 0.0f, 0.0f));
	scene->update(0.02f);
	const Vec3 place = wheelOf(car, "Right").transform()->worldMatrix().transformPoint(Vec3(0.0f, 0.0f, 0.0f));
	EXPECT_EQ(place, Vec3(12.0f, 0.0f, 2.0f));
}

TEST_P(GpuAssetManager, InstancesShareTheMeshesAndNothingElse)
{
	const MotifRef motif = assets->loadMotif("Car.lmotif");
	ASSERT_NE(motif, nullptr);
	Node& parking = scene->createNode("parking");
	Node& first = motif->instantiate(*scene);
	Node& second = motif->instantiate(*scene, parking);
	EXPECT_EQ(second.parent(), &parking);
	EXPECT_EQ(wheelOf(first, "Left").getComponent<MeshComponent>()->mesh(), wheelOf(second, "Left").getComponent<MeshComponent>()->mesh());

	Node& wheel = wheelOf(first, "Left");
	wheel.transform()->setPosition(Vec3(5.0f, 5.0f, 5.0f));
	wheel.setName("Flat");
	EXPECT_EQ(wheelOf(second, "Left").transform()->position(), Vec3(-1.0f, 0.0f, 0.0f));
	EXPECT_EQ(motif->nodes()[2].name, "Left");
	EXPECT_EQ(wheelOf(motif->instantiate(*scene), "Left").transform()->position(), Vec3(-1.0f, 0.0f, 0.0f));
}

// --- findMesh, findMaterial (ADR-0029, section 4) ---

TEST_P(GpuAssetManager, AMeshIsFoundByItsName)
{
	const lattice::renderer::MeshAsset wheel = assets->findMesh("Car.lmotif:Wheel");	// loads the motif
	EXPECT_EQ(wheel.name, "Car.lmotif:Wheel");
	EXPECT_NE(renderer->mesh(wheel.mesh), nullptr);
	EXPECT_EQ(assets->motifCount(), 1u);

	const MotifRef motif = assets->loadMotif("Car.lmotif");
	ASSERT_NE(motif, nullptr);
	EXPECT_EQ(motif->path(), "Car.lmotif");
	EXPECT_EQ(motif->mesh("Wheel").mesh, wheel.mesh);
	Node& car = motif->instantiate(*scene);
	EXPECT_EQ(wheelOf(car, "Left").getComponent<MeshComponent>()->mesh(), wheel.mesh);
}

// One name for each material of a mesh, and for each mesh when several have the same.
TEST_P(GpuAssetManager, EachPartHasItsOwnName)
{
	MotifData data = car();
	data.meshes.push_back(data.meshes[1]);
	write("Twice.lmotif", data);
	const MotifRef motif = assets->loadMotif("Twice.lmotif");
	ASSERT_NE(motif, nullptr);
	std::vector<MeshHandle> found;
	for (const char* name : { "Body", "Body.2", "Wheel", "Wheel.2" }) {
		const lattice::renderer::MeshAsset asset = motif->mesh(name);
		EXPECT_EQ(asset.name, std::string("Twice.lmotif:") + name);
		EXPECT_NE(renderer->mesh(asset.mesh), nullptr) << name;
		EXPECT_EQ(std::count(found.begin(), found.end(), asset.mesh), 0) << name;
		found.push_back(asset.mesh);
	}
	const std::vector<MeshComponent*> body = motif->instantiate(*scene).findChild("Body")->getComponents<MeshComponent>();
	ASSERT_EQ(body.size(), 2u);
	EXPECT_EQ(body[0]->mesh(), found[0]);
	EXPECT_EQ(body[1]->mesh(), found[1]);
}

TEST_P(GpuAssetManager, AMaterialIsFoundByItsName)
{
	MotifData data = cube({ .name = "Paint", .roughness = 0.25f }, {});
	data.materials.push_back({ .name = "Paint", .roughness = 0.75f });
	write("Cube.lmotif", data);
	const lattice::renderer::MaterialAsset first = assets->findMaterial("Cube.lmotif:Paint");
	const lattice::renderer::MaterialAsset second = assets->findMaterial("Cube.lmotif:Paint.2");
	EXPECT_EQ(first.name, "Cube.lmotif:Paint");
	EXPECT_EQ(second.name, "Cube.lmotif:Paint.2");
	EXPECT_NE(renderer->material(first.material), nullptr);
	EXPECT_NE(renderer->material(second.material), nullptr);
	EXPECT_NE(first.material, second.material);
	EXPECT_NE(first.owner, nullptr);
	EXPECT_EQ(assets->motifCount(), 1u);
}

TEST_P(GpuAssetManager, WhatIsFoundKeepsItsMotif)
{
	lattice::renderer::MeshAsset wheel = assets->findMesh("Car.lmotif:Wheel");
	ASSERT_NE(wheel.owner, nullptr);
	endFrame();
	EXPECT_EQ(assets->motifCount(), 1u);
	EXPECT_NE(renderer->mesh(wheel.mesh), nullptr);
	wheel.owner.reset();
	endFrame();
	EXPECT_EQ(assets->motifCount(), 0u);
}

TEST_P(GpuAssetManager, WhatIsNotFoundKeepsItsName)
{
	const auto expectMissing = [this](const char* name, std::string_view what) {
		SCOPED_TRACE(name);
		const lattice::renderer::MeshAsset mesh = assets->findMesh(name);
		EXPECT_EQ(mesh.name, name);
		EXPECT_TRUE(mesh.mesh.isNull());
		EXPECT_EQ(mesh.owner, nullptr);
		expectError(what);
	};
	const lattice::renderer::MeshAsset nothing = assets->findMesh("");	// not an error
	EXPECT_TRUE(nothing.name.empty());
	EXPECT_TRUE(nothing.mesh.isNull());
	EXPECT_TRUE(assets->findMaterial("").material.isNull());
	EXPECT_TRUE(errors.empty());

	expectMissing("Lorry.lmotif:Wheel", "Lorry.lmotif");
}

TEST_P(GpuAssetManager, ANameThatTheMotifDoesNotHaveIsAnError)
{
	const lattice::renderer::MeshAsset mesh = assets->findMesh("Car.lmotif:Wing");
	EXPECT_EQ(mesh.name, "Car.lmotif:Wing");
	EXPECT_TRUE(mesh.mesh.isNull());
	expectError("Car.lmotif has no mesh Wing");
	const lattice::renderer::MaterialAsset material = assets->findMaterial("Car.lmotif:Gold");
	EXPECT_EQ(material.name, "Car.lmotif:Gold");
	EXPECT_TRUE(material.material.isNull());
	expectError("Car.lmotif has no material Gold");
}

TEST_P(GpuAssetManager, ANameWithoutAColonIsAnError)
{
	EXPECT_EQ(assets->findMesh("Car.lmotif").name, "Car.lmotif");
	expectError("\"Car.lmotif\" is not the name of a mesh");
	EXPECT_EQ(assets->findMaterial("Paint").name, "Paint");
	expectError("\"Paint\" is not the name of a material");
}

// --- MeshComponent, by name (ADR-0029, section 4) ---

TEST_P(GpuAssetManager, AComponentFindsWhatItsNamesDesignate)
{
	write("Cube.lmotif", cube({ .name = "Paint" }, {}));
	MeshComponent& object = scene->createNode("cube").addComponent<MeshComponent>();
	object.setMeshName("Cube.lmotif:Cube");
	object.setMaterialName("Cube.lmotif:Paint");
	EXPECT_EQ(object.meshName(), "Cube.lmotif:Cube");
	EXPECT_EQ(object.materialName(), "Cube.lmotif:Paint");
	EXPECT_NE(renderer->mesh(object.mesh()), nullptr);
	EXPECT_NE(renderer->material(object.material()), nullptr);
	object.setMeshName(object.meshName());	// its own text
	EXPECT_EQ(object.meshName(), "Cube.lmotif:Cube");
	EXPECT_NE(renderer->mesh(object.mesh()), nullptr);

	object.setMeshName("");
	EXPECT_TRUE(object.mesh().isNull());
	object.setMaterialName("");
	EXPECT_TRUE(object.material().isNull());
	endFrame();
	EXPECT_EQ(assets->motifCount(), 0u);
}

// As a scene file does: the values come before the node is active.
TEST_P(GpuAssetManager, ANameGivenBeforeIsFoundWhenEnabled)
{
	Node& node = scene->createNode("wheel");
	node.setActive(false);
	MeshComponent& object = node.addComponent<MeshComponent>();
	object.setMeshName("Car.lmotif:Wheel");
	EXPECT_TRUE(object.mesh().isNull());
	EXPECT_EQ(assets->motifCount(), 0u);
	node.setActive(true);
	EXPECT_NE(renderer->mesh(object.mesh()), nullptr);
	EXPECT_TRUE(object.material().isNull());	// it has no name
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuAssetManager, AComponentKeepsItsMotif)
{
	Node& node = scene->createNode("wheel");
	MeshComponent& object = node.addComponent<MeshComponent>();
	object.setMeshName("Car.lmotif:Wheel");
	endFrame();
	EXPECT_EQ(assets->motifCount(), 1u);
	node.setActive(false);	// it can come back
	endFrame();
	EXPECT_EQ(assets->motifCount(), 1u);
	EXPECT_NE(renderer->mesh(object.mesh()), nullptr);
	scene->destroy(node);
	endFrame();
	EXPECT_EQ(assets->motifCount(), 0u);
}

TEST_P(GpuAssetManager, AMaterialAloneKeepsItsMotif)
{
	write("Cube.lmotif", cube({ .name = "Paint" }, {}));
	MeshComponent& object = scene->createNode("painted").addComponent<MeshComponent>();
	object.setMaterialName("Cube.lmotif:Paint");
	endFrame();
	EXPECT_EQ(assets->motifCount(), 1u);
	EXPECT_NE(renderer->material(object.material()), nullptr);
}

TEST_P(GpuAssetManager, AHandleReplacesTheName)
{
	write("Cube.lmotif", cube({ .name = "Paint" }, {}));
	MeshComponent& object = scene->createNode("cube").addComponent<MeshComponent>();
	object.setMeshName("Cube.lmotif:Cube");
	object.setMaterialName("Cube.lmotif:Paint");
	const MeshHandle mesh = renderer->createMesh(lattice::renderer::makeCube(1.0f), "By hand");
	const MaterialHandle material = renderer->createStandardMaterial("By hand");
	object.setMesh(mesh);
	object.setMaterial(material);
	EXPECT_TRUE(object.meshName().empty());
	EXPECT_TRUE(object.materialName().empty());
	endFrame();
	EXPECT_EQ(assets->motifCount(), 0u);

	object.node().setActive(false);
	object.node().setActive(true);
	EXPECT_EQ(object.mesh(), mesh);
	EXPECT_EQ(object.material(), material);
}

TEST_P(GpuAssetManager, AMissingFileIsFoundOnceItIsBack)
{
	Node& node = scene->createNode("wheel");
	MeshComponent& object = node.addComponent<MeshComponent>();
	object.setMeshName("Lorry.lmotif:Wheel");
	EXPECT_EQ(object.meshName(), "Lorry.lmotif:Wheel");
	EXPECT_TRUE(object.mesh().isNull());
	expectError("Lorry.lmotif");
	write("Lorry.lmotif", car());
	node.setActive(false);
	node.setActive(true);
	EXPECT_NE(renderer->mesh(object.mesh()), nullptr);
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuAssetManager, AMeshFoundByItsNameIsDrawn)
{
	Node& camera = scene->createNode("camera");
	camera.addComponent<Transform>(Vec3(0.0f, 0.0f, -2.0f));
	camera.addComponent<lattice::renderer::Camera>().setAntiAliasing(lattice::renderer::AntiAliasing::None);
	camera.getComponent<lattice::renderer::Camera>()->setExposure(-std::log2(1.2f));	// light is multiplied by 1
	write("Cube.lmotif", cube({ .name = "Lamp", .emissive = Vec3(1.0f, 2.0f, 3.0f) }, {}));
	MeshComponent& object = scene->createNode("cube").addComponent<MeshComponent>();
	object.setMaterialName("Cube.lmotif:Lamp");
	const Vec3 nothing = drawMiddle();
	object.setMeshName("Cube.lmotif:Cube");
	EXPECT_GT((drawMiddle() - nothing).length(), 0.1f);
	object.setMeshName("");
	EXPECT_LT((drawMiddle() - nothing).length(), 0.01f);
}

TEST_P(GpuAssetManager, ASavedSceneFindsItsModelsAgain)
{
	lattice::scene::ComponentTypes types;
	lattice::scene::registerComponents(types);
	lattice::renderer::registerComponents(types);
	MeshComponent& saved = scene->createNode("wheel").addComponent<MeshComponent>();
	saved.setMeshName("Car.lmotif:Wheel");
	saved.setCastsShadows(false);
	const lattice::asset::SceneData data = lattice::asset::captureScene(*scene, types);
	scene.reset();
	assets->collectUnused();
	EXPECT_EQ(assets->motifCount(), 0u);

	scene = std::make_unique<Scene>();
	scene->addSystem(*renderer);
	scene->addSystem<lattice::renderer::AssetSource>(*assets);
	lattice::asset::buildScene(data, *scene, types);
	const Node* node = scene->root().findChild("wheel");
	ASSERT_NE(node, nullptr);
	const MeshComponent* object = node->getComponent<MeshComponent>();
	ASSERT_NE(object, nullptr);
	EXPECT_EQ(object->meshName(), "Car.lmotif:Wheel");
	EXPECT_NE(renderer->mesh(object->mesh()), nullptr);
	EXPECT_FALSE(object->castsShadows());
}

// --- An instance knows its names ---

TEST_P(GpuAssetManager, AnInstanceHasTheNamesOfItsMotif)
{
	MotifData data = car();
	data.materials = { { .name = "Paint" }, { .name = "Rubber" } };
	data.meshes[0].parts[0].material = 0;	// the second part of the body has none
	data.meshes[1].parts[0].material = 1;
	write("Painted.lmotif", data);
	const MotifRef motif = assets->loadMotif("Painted.lmotif");
	ASSERT_NE(motif, nullptr);
	Node& painted = motif->instantiate(*scene);
	const std::vector<MeshComponent*> body = painted.findChild("Body")->getComponents<MeshComponent>();
	ASSERT_EQ(body.size(), 2u);
	EXPECT_EQ(body[0]->meshName(), "Painted.lmotif:Body");
	EXPECT_EQ(body[0]->materialName(), "Painted.lmotif:Paint");
	EXPECT_EQ(body[0]->mesh(), motif->mesh("Body").mesh);
	EXPECT_EQ(body[0]->material(), motif->material("Paint").material);
	EXPECT_EQ(body[1]->meshName(), "Painted.lmotif:Body.2");
	EXPECT_EQ(body[1]->materialName(), "");
	EXPECT_EQ(body[1]->mesh(), motif->mesh("Body.2").mesh);
	EXPECT_TRUE(body[1]->material().isNull());
	const MeshComponent& wheel = *wheelOf(painted, "Left").getComponent<MeshComponent>();
	EXPECT_EQ(wheel.meshName(), "Painted.lmotif:Wheel");
	EXPECT_EQ(wheel.materialName(), "Painted.lmotif:Rubber");
}

// What it needs is given by the motif: nothing is searched.
TEST_P(GpuAssetManager, AnInstanceDoesNotNeedASource)
{
	Scene alone;
	alone.addSystem(*renderer);
	Node& car = assets->loadMotif("Car.lmotif")->instantiate(alone);
	const MeshComponent& wheel = *wheelOf(car, "Left").getComponent<MeshComponent>();
	EXPECT_EQ(wheel.meshName(), "Car.lmotif:Wheel");
	assets->collectUnused();
	EXPECT_NE(renderer->mesh(wheel.mesh()), nullptr);
}

TEST_P(GpuAssetManager, AnInstanceThatShowsSomethingElseLetsItsMotifGo)
{
	write("Cube.lmotif", cube({ .name = "Paint" }, {}));
	Node& node = assets->loadMotif("Cube.lmotif")->instantiate(*scene);
	MeshComponent& object = *node.child(0).getComponent<MeshComponent>();
	object.setMesh({});
	endFrame();
	EXPECT_EQ(assets->motifCount(), 1u);	// its material
	object.setMaterial({});
	endFrame();
	EXPECT_EQ(assets->motifCount(), 0u);
}

TEST_P(GpuAssetManager, ASavedInstanceComesBack)
{
	lattice::scene::ComponentTypes types;
	lattice::scene::registerComponents(types);
	lattice::renderer::registerComponents(types);
	assets->loadMotif("Car.lmotif")->instantiate(*scene).transform()->setPosition(Vec3(10.0f, 0.0f, 0.0f));
	const lattice::asset::SceneData data = lattice::asset::captureScene(*scene, types);
	Logger::getInstance().flush();
	EXPECT_TRUE(warnings.empty());	// all of it is saved
	scene.reset();
	assets->collectUnused();
	EXPECT_EQ(assets->motifCount(), 0u);

	scene = std::make_unique<Scene>();
	scene->addSystem(*renderer);
	scene->addSystem<lattice::renderer::AssetSource>(*assets);
	lattice::asset::buildScene(data, *scene, types);
	EXPECT_EQ(scene->nodeCount(), 1u + 5u);
	Node* car = scene->root().findChild("Car");
	ASSERT_NE(car, nullptr);
	EXPECT_EQ(car->transform()->position(), Vec3(10.0f, 0.0f, 0.0f));
	const std::vector<MeshComponent*> body = car->findChild("Body")->getComponents<MeshComponent>();
	ASSERT_EQ(body.size(), 2u);
	EXPECT_NE(renderer->mesh(body[0]->mesh()), nullptr);
	EXPECT_NE(renderer->mesh(body[1]->mesh()), nullptr);
	EXPECT_NE(body[0]->mesh(), body[1]->mesh());
	ASSERT_NE(wheelOf(*car, "Right").getComponent<MeshComponent>(), nullptr);
	EXPECT_NE(renderer->mesh(wheelOf(*car, "Right").getComponent<MeshComponent>()->mesh()), nullptr);
}

// --- Shapes (ADR-0029, section 4) ---

TEST_P(GpuAssetManager, AShapeNeedsNoFile)
{
	const std::vector<std::pair<std::string, lattice::renderer::MeshData>> cases = {
		{ "Shapes:Cube", lattice::renderer::makeCube() },
		{ "Shapes:Sphere", lattice::renderer::makeSphere() },
		{ "Shapes:Plane", lattice::renderer::makePlane() },
	};
	for (const auto& [name, data] : cases) {
		SCOPED_TRACE(name);
		const lattice::renderer::MeshAsset found = assets->findMesh(name);
		EXPECT_EQ(found.name, name);
		EXPECT_NE(found.owner, nullptr);
		const lattice::renderer::Mesh* mesh = renderer->mesh(found.mesh);
		ASSERT_NE(mesh, nullptr);
		const lattice::renderer::Mesh* byHand = renderer->mesh(renderer->createMesh(data, "By hand"));
		ASSERT_NE(byHand, nullptr);
		mesh = renderer->mesh(found.mesh);	// createMesh can move it
		EXPECT_EQ(mesh->vertexCount, byHand->vertexCount);
		EXPECT_EQ(mesh->indexCount, byHand->indexCount);
		EXPECT_EQ(mesh->radius, byHand->radius);
	}
	EXPECT_EQ(assets->motifCount(), 0u);
}

TEST_P(GpuAssetManager, TheSameShapeIsMadeOnce)
{
	const MeshHandle cube = assets->findMesh("Shapes:Cube").mesh;
	EXPECT_FALSE(cube.isNull());
	endFrame();	// nothing uses it: it stays
	EXPECT_NE(renderer->mesh(cube), nullptr);
	MeshComponent& object = scene->createNode("crate").addComponent<MeshComponent>();
	object.setMeshName("Shapes:Cube");
	EXPECT_EQ(object.mesh(), cube);
	EXPECT_NE(assets->findMesh("Shapes:Sphere").mesh, cube);
}

TEST_P(GpuAssetManager, AShapeThatDoesNotExistKeepsItsName)
{
	const lattice::renderer::MeshAsset found = assets->findMesh("Shapes:Cone");
	EXPECT_EQ(found.name, "Shapes:Cone");
	EXPECT_TRUE(found.mesh.isNull());
	expectError("There is no shape Cone");
}

// --- .lmaterial files (ADR-0029, section 4) ---

TEST_P(GpuAssetManager, AMaterialFileIsTheOneMadeByHand)
{
	lattice::asset::MaterialData data;
	data.twoSided = true;
	data.masked = true;
	data.alphaCutoff = 0.25f;
	data.values = { { "baseColor", Vec4(0.5f, 0.25f, 0.125f, 1.0f) }, { "metallic", 1.0f }, { "emissive", Vec3(1.0f, 2.0f, 3.0f) } };
	writeMaterial("Leaf.lmaterial", data);
	const lattice::renderer::MaterialAsset found = assets->findMaterial("Leaf.lmaterial");
	EXPECT_EQ(found.name, "Leaf.lmaterial");
	EXPECT_NE(found.owner, nullptr);
	const lattice::renderer::Material* material = renderer->material(found.material);
	ASSERT_NE(material, nullptr);
	EXPECT_EQ(material->surfaceName(), "Standard");
	EXPECT_TRUE(material->isTwoSided());
	EXPECT_TRUE(material->isMasked());
	EXPECT_EQ(material->alphaCutoff(), 0.25f);

	const MaterialHandle handle = renderer->createStandardMaterial({ .name = "By hand", .twoSided = true, .masked = true });
	lattice::renderer::Material& byHand = *renderer->material(handle);
	byHand.set("baseColor", Vec4(0.5f, 0.25f, 0.125f, 1.0f));
	byHand.set("metallic", 1.0f);
	byHand.set("emissive", Vec3(1.0f, 2.0f, 3.0f));
	EXPECT_TRUE(std::ranges::equal(material->values(), byHand.values()));	// the roughness too, which the file does not give
}

TEST_P(GpuAssetManager, TheSameFileGivesTheSameMaterial)
{
	writeMaterial("Wood.lmaterial", {});
	const lattice::renderer::MaterialAsset first = assets->findMaterial("Wood.lmaterial");
	const lattice::renderer::MaterialAsset second = assets->findMaterial("Woods/../Wood.lmaterial");
	EXPECT_FALSE(first.material.isNull());
	EXPECT_EQ(first.material, second.material);
	EXPECT_EQ(assets->materialCount(), 1u);
}

TEST_P(GpuAssetManager, AMaterialFileStaysAsLongAsItIsUsed)
{
	writeMaterial("Wood.lmaterial", {});
	Node& node = scene->createNode("crate");
	node.addComponent<MeshComponent>().setMaterialName("Wood.lmaterial");
	const MaterialHandle wood = node.getComponent<MeshComponent>()->material();
	endFrame();
	EXPECT_EQ(assets->materialCount(), 1u);
	EXPECT_NE(renderer->material(wood), nullptr);
	scene->destroy(node);
	endFrame();
	EXPECT_EQ(assets->materialCount(), 0u);
	EXPECT_EQ(renderer->material(wood), nullptr);
}

TEST_P(GpuAssetManager, AnImageIsLoadedOnce)
{
	writeImage("Dots.png");
	lattice::asset::MaterialData data;
	data.images = { { "baseColorMap", "Dots.png", true } };
	writeMaterial("First.lmaterial", data);
	writeMaterial("Second.lmaterial", data);
	lattice::renderer::MaterialAsset first = assets->findMaterial("First.lmaterial");
	lattice::renderer::MaterialAsset second = assets->findMaterial("Second.lmaterial");
	EXPECT_EQ(assets->materialCount(), 2u);
	EXPECT_EQ(assets->imageCount(), 1u);

	// The same file, as numbers: another texture.
	data.images = { { "normalMap", "Dots.png", false } };
	writeMaterial("Third.lmaterial", data);
	lattice::renderer::MaterialAsset third = assets->findMaterial("Third.lmaterial");
	EXPECT_EQ(assets->imageCount(), 2u);

	third = {};
	first = {};
	endFrame();
	EXPECT_EQ(assets->materialCount(), 1u);
	EXPECT_EQ(assets->imageCount(), 1u);	// the second one uses it
	second = {};
	endFrame();	// the material and its image, in the same frame
	EXPECT_EQ(assets->materialCount(), 0u);
	EXPECT_EQ(assets->imageCount(), 0u);
}

TEST_P(GpuAssetManager, AMaterialFileIsDrawnWithItsImage)
{
	Node& camera = scene->createNode("camera");
	camera.addComponent<Transform>(Vec3(0.0f, 0.0f, -2.0f));
	camera.addComponent<lattice::renderer::Camera>().setAntiAliasing(lattice::renderer::AntiAliasing::None);
	camera.getComponent<lattice::renderer::Camera>()->setExposure(-std::log2(1.2f));	// light is multiplied by 1
	writeImage("Dots.png");
	lattice::asset::MaterialData data;
	data.values = { { "baseColor", Vec4(0.0f, 0.0f, 0.0f, 1.0f) }, { "emissive", Vec3(1.0f, 2.0f, 3.0f) } };
	data.images = { { "emissiveMap", "Dots.png", true } };
	writeMaterial("Lamp.lmaterial", data);
	write("Cube.lmotif", cube({ .name = "Paint" }, {}));
	MeshComponent& object = scene->createNode("cube").addComponent<MeshComponent>();
	object.setMeshName("Cube.lmotif:Cube");
	object.setMaterialName("Lamp.lmaterial");
	const Vec3 drawn = drawMiddle();
	EXPECT_NEAR(drawn.x, 1.0f, 0.05f);
	EXPECT_NEAR(drawn.y, 2.0f * 0.2158f, 0.05f);	// 128, which is a colour
	EXPECT_NEAR(drawn.z, 0.0f, 0.05f);
}

TEST_P(GpuAssetManager, AMaterialWithoutItsImageIsStillAMaterial)
{
	lattice::asset::MaterialData data;
	data.images = { { "baseColorMap", "Gone.png", true } };
	writeMaterial("Wood.lmaterial", data);
	const lattice::renderer::MaterialAsset found = assets->findMaterial("Wood.lmaterial");
	EXPECT_NE(renderer->material(found.material), nullptr);
	EXPECT_EQ(assets->imageCount(), 0u);
	expectError("Gone.png");
}

TEST_P(GpuAssetManager, AWrongValueIsLeftOut)
{
	const std::vector<std::pair<lattice::asset::FieldData, const char*>> cases = {
		{ { "shine", 1.0f }, "shine" },	// the surface has none
		{ { "roughness", true }, "roughness" },
		{ { "roughness", std::string("rough") }, "roughness" },
		{ { "roughness", std::numeric_limits<float>::infinity() }, "roughness" },
		{ { "emissive", Vec3(1.0f, std::numeric_limits<float>::quiet_NaN(), 1.0f) }, "emissive" },
	};
	const MaterialHandle plain = renderer->createStandardMaterial("Plain");
	int i = 0;
	for (const auto& [value, what] : cases) {
		const std::string name = "Wrong" + std::to_string(i++) + ".lmaterial";
		SCOPED_TRACE(name);
		lattice::asset::MaterialData data;
		data.values = { value };
		writeMaterial(name.c_str(), data);
		const lattice::renderer::MaterialAsset found = assets->findMaterial(name);
		const lattice::renderer::Material* material = renderer->material(found.material);
		ASSERT_NE(material, nullptr);
		EXPECT_TRUE(std::ranges::equal(material->values(), renderer->material(plain)->values()));
		expectError(what);
	}
}

TEST_P(GpuAssetManager, AMaterialFileThatCannotBeUsedKeepsItsName)
{
	lattice::renderer::MaterialAsset found = assets->findMaterial("Gone.lmaterial");
	EXPECT_EQ(found.name, "Gone.lmaterial");
	EXPECT_TRUE(found.material.isNull());
	EXPECT_EQ(found.owner, nullptr);
	expectError("Gone.lmaterial");
	writeMaterial("Gone.lmaterial", {});
	EXPECT_FALSE(assets->findMaterial("Gone.lmaterial").material.isNull());	// it is back

	lattice::asset::MaterialData data;
	data.surface = "NoSuchSurface";
	writeMaterial("Odd.lmaterial", data);
	found = assets->findMaterial("Odd.lmaterial");
	EXPECT_EQ(found.name, "Odd.lmaterial");
	EXPECT_TRUE(found.material.isNull());
	EXPECT_EQ(assets->materialCount(), 1u);	// Gone.lmaterial
	Logger::getInstance().flush();
	EXPECT_FALSE(errors.empty());	// the Renderer says why
	errors.clear();
}

// --- loadMotif ---

TEST_P(GpuAssetManager, TheSamePathGivesTheSameMotif)
{
	const MotifRef motif = assets->loadMotif("Car.lmotif");
	ASSERT_NE(motif, nullptr);
	std::filesystem::remove(folder / "Car.lmotif");	// read once
	EXPECT_EQ(assets->loadMotif("Car.lmotif"), motif);
	EXPECT_EQ(assets->loadMotif("Cars/../Car.lmotif"), motif);
	EXPECT_EQ(assets->motifCount(), 1u);
}

TEST_P(GpuAssetManager, AFileThatCannotBeReadGivesNullAndSaysWhy)
{
	EXPECT_EQ(assets->loadMotif("Missing.lmotif"), nullptr);
	expectError("Missing.lmotif");

	std::ofstream(folder / "Damaged.lmotif", std::ios::binary) << "not a motif at all";
	EXPECT_EQ(assets->loadMotif("Damaged.lmotif"), nullptr);
	expectError("Damaged.lmotif");

	// A mesh the renderer refuses, after one it took.
	MotifData motif = car();
	motif.meshes[1].parts.push_back({});
	write("Empty.lmotif", motif);
	EXPECT_EQ(assets->loadMotif("Empty.lmotif"), nullptr);
	expectError("Empty/Wheel");
	EXPECT_EQ(assets->motifCount(), 0u);
}

// --- Materials ---

TEST_P(GpuAssetManager, EachPartHasItsMaterial)
{
	MotifData data = car();
	data.materials = { { .name = "Glass", .twoSided = true, .masked = true, .alphaCutoff = 0.25f }, { .name = "Paint" } };
	data.meshes[0].parts[0].material = 1;
	data.meshes[0].parts[1].material = 0;
	write("Car.lmotif", data);
	const MotifRef motif = assets->loadMotif("Car.lmotif");
	ASSERT_NE(motif, nullptr);
	Node& first = motif->instantiate(*scene);
	const std::vector<MeshComponent*> parts = first.findChild("Body")->getComponents<MeshComponent>();
	ASSERT_EQ(parts.size(), 2u);
	EXPECT_EQ(renderer->material(parts[0]->material())->name(), "Car/Paint");
	EXPECT_EQ(renderer->material(parts[1]->material())->name(), "Car/Glass");
	EXPECT_TRUE(renderer->material(parts[1]->material())->isTwoSided());
	EXPECT_FALSE(renderer->material(parts[0]->material())->isTwoSided());
	EXPECT_TRUE(renderer->material(parts[1]->material())->isMasked());
	EXPECT_EQ(renderer->material(parts[1]->material())->alphaCutoff(), 0.25f);
	EXPECT_FALSE(renderer->material(parts[0]->material())->isMasked());
	// None in the model, none here: the Renderer draws the checkerboard (ADR-0029, section 2).
	EXPECT_TRUE(wheelOf(first, "Left").getComponent<MeshComponent>()->material().isNull());
	// Shared by the instances.
	EXPECT_EQ(motif->instantiate(*scene).findChild("Body")->getComponent<MeshComponent>()->material(), parts[0]->material());
}

TEST_P(GpuAssetManager, AMaterialLooksLikeTheOneMadeByHand)
{
	Node& camera = scene->createNode("camera");
	camera.addComponent<Transform>(Vec3(0.0f, 0.0f, -2.0f));
	camera.addComponent<lattice::renderer::Camera>().setAntiAliasing(lattice::renderer::AntiAliasing::None);
	camera.getComponent<lattice::renderer::Camera>()->setExposure(-std::log2(1.2f));	// light is multiplied by 1
	Node& sun = scene->createNode("sun");
	sun.addComponent<Transform>(Vec3(0.0f, 0.0f, 0.0f), Quat::fromAxisAngle(Vec3::UNIT_Y, 0.6f));
	sun.addComponent<lattice::renderer::Light>(lattice::renderer::LightType::Directional).setIntensity(4.0f);
	renderer->setAmbientLight({ Vec3(1.0f, 1.0f, 1.0f), Vec3(1.0f, 1.0f, 1.0f) });

	struct Case {
		const char* map;
		std::uint32_t MotifMaterial::* index;
		std::array<int, 3> color;
		bool isColor;
		bool isNormal;
	};
	const std::vector<Case> cases = {
		{ "baseColorMap", &MotifMaterial::baseColorMap, { 200, 60, 20 }, true, false },
		{ "normalMap", &MotifMaterial::normalMap, { 220, 128, 200 }, false, true },
		{ "ormMap", &MotifMaterial::ormMap, { 60, 90, 200 }, false, false },
		{ "emissiveMap", &MotifMaterial::emissiveMap, { 20, 200, 90 }, true, false },
	};
	const MotifMaterial plain{ .name = "Paint", .baseColor = Vec4(0.9f, 0.5f, 0.7f, 1.0f), .emissive = Vec3(1.0f, 2.0f, 3.0f), .metallic = 0.75f, .roughness = 0.9f };
	for (const Case& test : cases) {
		SCOPED_TRACE(test.map);
		MotifMaterial material = plain;
		material.*test.index = 1;	// the first texture is not used
		const std::string file = std::string(test.map) + ".lmotif";
		write(file.c_str(), cube(material, { flatTexture({ 1, 2, 3 }), flatTexture(test.color, test.isColor, test.isNormal) }));
		const MotifRef motif = assets->loadMotif(file);
		ASSERT_NE(motif, nullptr);
		Node& node = motif->instantiate(*scene);
		const Vec3 drawn = drawMiddle();

		// The same without compression.
		std::vector<std::uint8_t> pixel{ static_cast<std::uint8_t>(test.color[0]), static_cast<std::uint8_t>(test.color[1]), static_cast<std::uint8_t>(test.color[2]), 255 };
		const lattice::rhi::TextureLevel level{ pixel.data() };
		lattice::rhi::TextureDesc desc;
		desc.usage = lattice::rhi::TextureUsage::Sampled;
		desc.format = test.isColor ? lattice::rhi::Format::RGBA8UnormSrgb : lattice::rhi::Format::RGBA8Unorm;
		desc.width = 1;
		desc.height = 1;
		desc.levels = { &level, 1 };
		const lattice::rhi::TextureHandle texture = device->createTexture(desc);
		const MaterialHandle handle = renderer->createStandardMaterial("By hand");
		lattice::renderer::Material& byHand = *renderer->material(handle);
		byHand.set("baseColor", plain.baseColor);
		byHand.set("emissive", plain.emissive);
		byHand.set("metallic", plain.metallic);
		byHand.set("roughness", plain.roughness);
		node.child(0).getComponent<MeshComponent>()->setMaterial(handle);
		const Vec3 withoutMap = drawMiddle();
		byHand.setTexture(test.map, texture);
		const Vec3 expected = drawMiddle();

		EXPECT_NEAR(drawn.x, expected.x, 0.02f);
		EXPECT_NEAR(drawn.y, expected.y, 0.02f);
		EXPECT_NEAR(drawn.z, expected.z, 0.02f);
		EXPECT_GT((drawn - withoutMap).length(), 0.1f);	// the image is seen
		scene->destroy(node);
		scene->update(0.02f);
		renderer->destroy(handle);
		device->destroy(texture);
	}
}

TEST_P(GpuAssetManager, TheSameImageInTwoMotifsIsOneTexture)
{
	const MotifTexture wood = flatTexture({ 200, 100, 50 }, true);
	const MotifTexture metal = flatTexture({ 255, 90, 200 });
	write("Table.lmotif", cube({ .name = "Wood", .baseColorMap = 0 }, { wood }));
	write("Lamp.lmotif", cube({ .name = "Wood", .baseColorMap = 1, .ormMap = 0 }, { metal, wood }));
	MotifRef table = assets->loadMotif("Table.lmotif");
	EXPECT_EQ(assets->textureCount(), 1u);
	MotifRef lamp = assets->loadMotif("Lamp.lmotif");
	ASSERT_NE(table, nullptr);
	ASSERT_NE(lamp, nullptr);
	EXPECT_EQ(assets->textureCount(), 2u);

	const MaterialHandle material = lamp->instantiate(*scene).child(0).getComponent<MeshComponent>()->material();
	scene->update(0.02f);
	table.reset();
	endFrame();
	EXPECT_EQ(assets->motifCount(), 1u);
	EXPECT_EQ(assets->textureCount(), 2u);	// the lamp still has the wood
	scene->destroy(*scene->root().findChild("Lamp"));
	lamp.reset();
	endFrame();
	EXPECT_EQ(assets->textureCount(), 0u);
	EXPECT_EQ(renderer->material(material), nullptr);
}

TEST_P(GpuAssetManager, AMotifThatFailsLeavesNothing)
{
	const MotifTexture wood = flatTexture({ 200, 100, 50 }, true);
	write("Table.lmotif", cube({ .name = "Wood", .baseColorMap = 0 }, { wood }));
	MotifData broken = cube({ .name = "Wood", .baseColorMap = 0 }, { wood, flatTexture({ 1, 2, 3 }) });
	broken.meshes[0].parts.push_back({});	// a mesh the renderer refuses, after all the rest
	write("Broken.lmotif", broken);
	const MotifRef table = assets->loadMotif("Table.lmotif");
	ASSERT_NE(table, nullptr);
	EXPECT_EQ(assets->loadMotif("Broken.lmotif"), nullptr);
	expectError("Broken/Cube");
	EXPECT_EQ(assets->textureCount(), 1u);
}

// --- Lifetime ---

TEST_P(GpuAssetManager, AMotifStaysUntilItsLastInstanceIsGone)
{
	MotifRef motif = assets->loadMotif("Car.lmotif");
	ASSERT_NE(motif, nullptr);
	Node& first = motif->instantiate(*scene);
	Node& second = motif->instantiate(*scene);
	const MeshHandle wheel = wheelOf(first, "Left").getComponent<MeshComponent>()->mesh();
	motif.reset();
	scene->destroy(first);
	endFrame();
	EXPECT_NE(renderer->mesh(wheel), nullptr);

	// One wheel, elsewhere, is still an instance.
	Node& kept = wheelOf(second, "Right");
	kept.setParent(scene->root());
	scene->destroy(second);
	endFrame();
	EXPECT_EQ(assets->motifCount(), 1u);
	EXPECT_NE(renderer->mesh(kept.getComponent<MeshComponent>()->mesh()), nullptr);

	scene->destroy(kept);
	endFrame();
	EXPECT_EQ(assets->motifCount(), 0u);
	EXPECT_EQ(renderer->mesh(wheel), nullptr);

	EXPECT_NE(assets->loadMotif("Car.lmotif"), nullptr);	// read again
}

TEST_P(GpuAssetManager, AReferenceIsEnoughToKeepAMotif)
{
	MotifRef motif = assets->loadMotif("Car.lmotif");
	ASSERT_NE(motif, nullptr);
	endFrame();
	EXPECT_EQ(assets->motifCount(), 1u);

	// Released and asked for again in the same frame: not read twice.
	const Motif* before = motif.get();
	motif.reset();
	std::filesystem::remove(folder / "Car.lmotif");
	motif = assets->loadMotif("Car.lmotif");
	EXPECT_EQ(motif.get(), before);
	motif.reset();
	endFrame();
	EXPECT_EQ(assets->motifCount(), 0u);
}

// --- In an application ---

namespace {
	// Shows Car.lmotif of tests/Motifs, converted by the build, then destroys it.
	class MotifApp final : public lattice::engine::Application {
	public:
		using Application::Application;
		std::uint32_t draws = 0;
		std::size_t motifsAtTheEnd = 1;

	protected:
		void onStartup() override
		{
			Node& camera = scene().createNode("camera");
			camera.addComponent<Transform>(Vec3(-1.0f, 2.0f, -10.0f));
			camera.addComponent<lattice::renderer::Camera>();
			const MotifRef motif = assets().loadMotif("Car.lmotif");
			ASSERT_NE(motif, nullptr);
			_car = &motif->instantiate(scene());
		}

		void onRender(float) override
		{
			++_frame;
			if (_frame == 2) {
				draws = renderer().stats().draws;
				scene().destroy(*_car);
			} else if (_frame == 4) {
				motifsAtTheEnd = assets().motifCount();
				requestQuit();
			}
		}

	private:
		Node* _car = nullptr;
		int _frame = 0;
	};
}

TEST_P(GpuAssetManager, AnApplicationShowsAndReleasesAModel)
{
	lattice::engine::ApplicationDesc desc;
	desc.window.width = 320;
	desc.window.height = 240;
	desc.window.visible = false;
	MotifApp app(desc);
	EXPECT_EQ(app.scene().system<lattice::renderer::AssetSource>(), &app.assets());	// for the components
	ASSERT_EQ(app.run(), 0);
	EXPECT_EQ(app.draws, 3u);
	EXPECT_EQ(app.motifsAtTheEnd, 0u);
}

// All the names of the lists of the editor can be found.
TEST_P(GpuAssetManager, TheListsOnlyHaveNamesThatAreFound)
{
	ASSERT_TRUE(lattice::asset::saveMaterialFile(folder / "Paint.lmaterial", {}));
	const std::vector<std::string> meshes = assets->meshNames();
	const std::vector<std::string> materials = assets->materialNames();
	EXPECT_GT(meshes.size(), 3u);	// more than the shapes
	EXPECT_FALSE(materials.empty());
	for (const std::string& name : meshes)
		EXPECT_FALSE(assets->findMesh(name).mesh.isNull()) << name;
	for (const std::string& name : materials)
		EXPECT_FALSE(assets->findMaterial(name).material.isNull()) << name;
}

LATTICE_TEST_ON_EACH_BACKEND(GpuAssetManager);
