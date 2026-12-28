#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "Asset/AssetManager.h"
#include "Asset/Motif.h"
#include "Asset/MotifFile.h"
#include "D3D12/Device.h"
#include "Engine/Application.h"
#include "Logging/Logger.h"
#include "Renderer/Camera.h"
#include "Renderer/MeshRenderer.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0026, sections 1 and 8: motifs loaded from files, and copied into a scene.

namespace {
	using lattice::Logger;
	using lattice::asset::AssetManager;
	using lattice::asset::Motif;
	using lattice::asset::MotifData;
	using lattice::asset::MotifInstance;
	using lattice::asset::MotifRef;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::renderer::MeshHandle;
	using lattice::renderer::MeshRenderer;
	using lattice::renderer::Renderer;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category, std::string_view msg, std::string_view) override
		{
			if (level >= Level::Error)
				_errors.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
	};

	class AssetManagerTest : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));

			device = lattice::d3d12::Device::create();
			if (device == nullptr)
				GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
			folder = std::filesystem::path(testing::TempDir()) / "lattice assets" / testing::UnitTest::GetInstance()->current_test_info()->name();
			std::filesystem::create_directories(folder);
			renderer = std::make_unique<Renderer>(*device);
			assets = std::make_unique<AssetManager>(*renderer, folder);
			scene = std::make_unique<Scene>();
			scene->addSystem(*renderer);
			write("Car.motif", car());
		}

		void TearDown() override
		{
			scene.reset();
			assets.reset();
			renderer.reset();
			Logger& logger = Logger::getInstance();
			logger.flush();
			for (const std::string& error : errors)
				ADD_FAILURE() << error;
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
			std::error_code ignored;
			if (!folder.empty())
				std::filesystem::remove_all(folder, ignored);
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

		// One error, that says what; then it is forgotten.
		void expectError(std::string_view what)
		{
			Logger::getInstance().flush();
			ASSERT_EQ(errors.size(), 1u);
			EXPECT_NE(errors[0].find(what), std::string::npos) << errors[0];
			errors.clear();
		}

		// What the main loop does at the end of a frame.
		void endFrame()
		{
			scene->update(0.02f);
			assets->collectUnused();
		}

		static Node& wheelOf(Node& car, const char* name) { return *car.findChild("Body")->findChild("Axle")->findChild(name); }

		std::vector<std::string> errors;
		std::filesystem::path folder;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<Renderer> renderer;
		std::unique_ptr<AssetManager> assets;
		std::unique_ptr<Scene> scene;
	private:
		Level _previousLevel{ Level::Info };
	};
}

// --- instantiate ---

TEST_F(AssetManagerTest, AnInstanceIsTheTreeOfTheMotif)
{
	const MotifRef motif = assets->loadMotif("Car.motif");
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
	EXPECT_EQ(body.getComponents<MeshRenderer>().size(), 2u);	// one per material
	Node& axle = body.child(0);
	EXPECT_EQ(axle.getComponent<MeshRenderer>(), nullptr);
	EXPECT_EQ(axle.getComponent<MotifInstance>(), nullptr);
	Node& left = wheelOf(car, "Left");
	EXPECT_EQ(left.transform()->rotation(), Quat(0.0f, 1.0f, 0.0f, 0.0f));
	const MeshHandle wheel = left.getComponent<MeshRenderer>()->mesh();
	EXPECT_NE(renderer->mesh(wheel), nullptr);
	EXPECT_EQ(wheel, wheelOf(car, "Right").getComponent<MeshRenderer>()->mesh());

	// Moving the car moves its wheels, through the scale of the axle.
	car.transform()->setPosition(Vec3(10.0f, 0.0f, 0.0f));
	scene->update(0.02f);
	const Vec3 place = wheelOf(car, "Right").transform()->worldMatrix().transformPoint(Vec3(0.0f, 0.0f, 0.0f));
	EXPECT_EQ(place, Vec3(12.0f, 0.0f, 2.0f));
}

TEST_F(AssetManagerTest, InstancesShareTheMeshesAndNothingElse)
{
	const MotifRef motif = assets->loadMotif("Car.motif");
	ASSERT_NE(motif, nullptr);
	Node& parking = scene->createNode("parking");
	Node& first = motif->instantiate(*scene);
	Node& second = motif->instantiate(*scene, parking);
	EXPECT_EQ(second.parent(), &parking);
	EXPECT_EQ(wheelOf(first, "Left").getComponent<MeshRenderer>()->mesh(), wheelOf(second, "Left").getComponent<MeshRenderer>()->mesh());

	Node& wheel = wheelOf(first, "Left");
	wheel.transform()->setPosition(Vec3(5.0f, 5.0f, 5.0f));
	wheel.setName("Flat");
	EXPECT_EQ(wheelOf(second, "Left").transform()->position(), Vec3(-1.0f, 0.0f, 0.0f));
	EXPECT_EQ(motif->nodes()[2].name, "Left");
	EXPECT_EQ(wheelOf(motif->instantiate(*scene), "Left").transform()->position(), Vec3(-1.0f, 0.0f, 0.0f));
}

// --- loadMotif ---

TEST_F(AssetManagerTest, TheSamePathGivesTheSameMotif)
{
	const MotifRef motif = assets->loadMotif("Car.motif");
	ASSERT_NE(motif, nullptr);
	std::filesystem::remove(folder / "Car.motif");	// read once
	EXPECT_EQ(assets->loadMotif("Car.motif"), motif);
	EXPECT_EQ(assets->loadMotif("Cars/../Car.motif"), motif);
	EXPECT_EQ(assets->motifCount(), 1u);
}

TEST_F(AssetManagerTest, AFileThatCannotBeReadGivesNullAndSaysWhy)
{
	EXPECT_EQ(assets->loadMotif("Missing.motif"), nullptr);
	expectError("Missing.motif");

	std::ofstream(folder / "Damaged.motif", std::ios::binary) << "not a motif at all";
	EXPECT_EQ(assets->loadMotif("Damaged.motif"), nullptr);
	expectError("Damaged.motif");

	// A mesh the renderer refuses, after one it took.
	MotifData motif = car();
	motif.meshes[1].parts.push_back({});
	write("Empty.motif", motif);
	EXPECT_EQ(assets->loadMotif("Empty.motif"), nullptr);
	expectError("Empty/Wheel");
	EXPECT_EQ(assets->motifCount(), 0u);
}

// --- Lifetime ---

TEST_F(AssetManagerTest, AMotifStaysUntilItsLastInstanceIsGone)
{
	MotifRef motif = assets->loadMotif("Car.motif");
	ASSERT_NE(motif, nullptr);
	Node& first = motif->instantiate(*scene);
	Node& second = motif->instantiate(*scene);
	const MeshHandle wheel = wheelOf(first, "Left").getComponent<MeshRenderer>()->mesh();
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
	EXPECT_NE(renderer->mesh(kept.getComponent<MeshRenderer>()->mesh()), nullptr);

	scene->destroy(kept);
	endFrame();
	EXPECT_EQ(assets->motifCount(), 0u);
	EXPECT_EQ(renderer->mesh(wheel), nullptr);

	EXPECT_NE(assets->loadMotif("Car.motif"), nullptr);	// read again
}

TEST_F(AssetManagerTest, AReferenceIsEnoughToKeepAMotif)
{
	MotifRef motif = assets->loadMotif("Car.motif");
	ASSERT_NE(motif, nullptr);
	endFrame();
	EXPECT_EQ(assets->motifCount(), 1u);

	// Released and asked for again in the same frame: not read twice.
	const Motif* before = motif.get();
	motif.reset();
	std::filesystem::remove(folder / "Car.motif");
	motif = assets->loadMotif("Car.motif");
	EXPECT_EQ(motif.get(), before);
	motif.reset();
	endFrame();
	EXPECT_EQ(assets->motifCount(), 0u);
}

// --- In an application ---

namespace {
	// Shows Car.motif of tests/Motifs, converted by the build, then destroys it.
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
			const MotifRef motif = assets().loadMotif("Car.motif");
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

TEST_F(AssetManagerTest, AnApplicationShowsAndReleasesAModel)
{
	lattice::engine::ApplicationDesc desc;
	desc.window.width = 320;
	desc.window.height = 240;
	desc.window.visible = false;
	MotifApp app(desc);
	ASSERT_EQ(app.run(), 0);
	EXPECT_EQ(app.draws, 3u);
	EXPECT_EQ(app.motifsAtTheEnd, 0u);
}
