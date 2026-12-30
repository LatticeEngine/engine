#include "DemoScene.h"

#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "Asset/AssetManager.h"
#include "Asset/MaterialFile.h"
#include "Asset/Motif.h"
#include "Asset/SceneConversion.h"
#include "Asset/SceneFile.h"
#include "Math/Color.h"
#include "Math/MathsGeneral.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "Renderer/Camera.h"
#include "Renderer/Light.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/RegisterComponents.h"
#include "Renderer/Sky.h"
#include "SandboxComponents.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

namespace sandbox {
	using lattice::asset::MaterialData;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::math::toRadians;
	using lattice::renderer::Camera;
	using lattice::renderer::Light;
	using lattice::renderer::LightType;
	using lattice::renderer::MeshComponent;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	namespace {
		constexpr int kSpheres = 5;	// in each row

		// A colour picked on screen, as the engine wants it.
		Vec4 color(float red, float green, float blue)
		{
			return lattice::math::srgbToLinear(Vec4(red, green, blue, 1.0f));
		}

		// The light of the bulb, and of the small sphere that shows it.
		Vec3 warmColor()
		{
			return color(1.0f, 0.85f, 0.65f).xyz();
		}

		// A material of the surface of the engine.
		MaterialData standard(const Vec4& baseColor, float metallic, float roughness)
		{
			MaterialData material;
			material.values = { { "baseColor", baseColor }, { "metallic", metallic }, { "roughness", roughness } };
			return material;
		}

		// name is without the extension: "Gold1".
		bool writeMaterial(const std::filesystem::path& folder, const std::string& name, const MaterialData& material)
		{
			return lattice::asset::saveMaterialFile(folder / (name + ".lmaterial"), material);
		}

		MeshComponent& addMesh(Node& node, const std::string& mesh, const std::string& material)
		{
			MeshComponent& component = node.addComponent<MeshComponent>();
			component.setMeshName(mesh);
			component.setMaterialName(material);
			return component;
		}

		void addCamera(Scene& scene)
		{
			Node& node = scene.createNode("camera");
			Camera& camera = node.addComponent<Camera>();
			camera.setExposure(3.5f);	// of a room, until the first measure
			camera.setExposureMode(lattice::renderer::ExposureMode::Automatic);	// follows the lights
			node.addComponent<Orbit>();
		}

		void addObjects(Scene& scene)
		{
			Node& floor = scene.createNode("floor");
			floor.addComponent<Transform>().setScale(Vec3(12.0f, 1.0f, 12.0f));
			addMesh(floor, "Shapes:Plane", "Floor.lmaterial");

			Node& crate = scene.createNode("crate");
			crate.addComponent<Transform>(Vec3(0.0f, 0.5f, 1.5f));
			addMesh(crate, "Shapes:Cube", "Crate.lmaterial");
			crate.addComponent<Spin>(12.0f);

			// Two rows of spheres, from polished on the left to matte on the right: plastic, then gold.
			for (int i = 0; i < kSpheres; ++i)
				for (const auto& [name, z] : { std::pair("Plastic", 0.0f), std::pair("Gold", -1.2f) })
				{
					Node& sphere = scene.createNode("sphere");
					sphere.addComponent<Transform>(Vec3(static_cast<float>(i - kSpheres / 2), 0.4f, z)).setScale(Vec3(0.8f, 0.8f, 0.8f));
					addMesh(sphere, "Shapes:Sphere", std::format("{}{}.lmaterial", name, i + 1));
				}
		}

		bool addCar(Scene& scene, lattice::asset::AssetManager& assets)
		{
			const lattice::asset::MotifRef motif = assets.loadMotif("Car.lmotif");
			if (motif == nullptr)
				return false;	// logged
			constexpr float kSecondsPerLap = 24.0f;
			constexpr float kLapRadius = 4.4f;
			constexpr float kWheelRadius = 0.17f;
			Node& car = motif->instantiate(scene);
			car.addComponent<Drive>(kSecondsPerLap, kLapRadius);
			for (const std::string_view name : { "WheelFrontLeft", "WheelFrontRight", "WheelBackLeft", "WheelBackRight" })
				if (Node* wheel = car.findChild(name))
					wheel->addComponent<Roll>(kSecondsPerLap * kWheelRadius / kLapRadius);	// without sliding
			return true;
		}

		// A model that does not move. yaw is in degrees.
		bool addModel(Scene& scene, lattice::asset::AssetManager& assets, const char* file, const Vec3& position, float yaw, float scale)
		{
			const lattice::asset::MotifRef motif = assets.loadMotif(file);
			if (motif == nullptr)
				return false;	// logged
			Transform& transform = *motif->instantiate(scene).transform();
			transform.setPosition(position);
			transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, toRadians(yaw)));
			transform.setScale(Vec3(scale, scale, scale));
			return true;
		}

		void addLights(Scene& scene)
		{
			scene.createNode("sky").addComponent<lattice::renderer::Sky>();
			Node& sun = scene.createNode("sun");
			sun.addComponent<Transform>().setRotation(Quat::fromEuler(toRadians(25.0f), toRadians(150.0f), 0.0f));
			sun.addComponent<Light>(LightType::Directional).setIntensity(120'000.0f);	// above the air, which gives it its colour

			// A bulb of 60 W, with a small sphere of 5 cm to see it.
			Node& bulb = scene.createNode("bulb");
			bulb.addComponent<Transform>();
			bulb.addComponent<GoAround>(10.0f, Vec3(0.0f, 1.6f, 0.2f), 2.2f, 1.6f);
			Light& bulbLight = bulb.addComponent<Light>(LightType::Point);
			bulbLight.setIntensity(800.0f);
			bulbLight.setColor(warmColor());
			bulbLight.setRange(8.0f);
			Node& glow = scene.createNode("glow", bulb);
			glow.addComponent<Transform>().setScale(Vec3(0.1f, 0.1f, 0.1f));
			addMesh(glow, "Shapes:Sphere", "Bulb.lmaterial").setCastsShadows(false);	// the light is inside

			// A torch on the left, which sweeps over the spheres.
			Node& torch = scene.createNode("torch");
			torch.addComponent<Transform>(Vec3(-3.5f, 1.5f, -2.8f));
			torch.addComponent<Sweep>(8.0f, toRadians(20.0f), toRadians(50.0f), toRadians(25.0f));
			Light& torchLight = torch.addComponent<Light>(LightType::Spot);
			torchLight.setIntensity(1000.0f);
			torchLight.setColor(color(0.85f, 0.92f, 1.0f).xyz());
			torchLight.setRange(10.0f);
			torchLight.setAngles(toRadians(10.0f), toRadians(16.0f));
			Node& body = scene.createNode("body", torch);
			body.addComponent<Transform>(Vec3(0.0f, 0.0f, -0.15f)).setScale(Vec3(0.08f, 0.08f, 0.3f));
			addMesh(body, "Shapes:Cube", "Torch.lmaterial");
		}
	}

	lattice::scene::ComponentTypes demoTypes()
	{
		lattice::scene::ComponentTypes types;
		lattice::scene::registerComponents(types);
		lattice::renderer::registerComponents(types);
		sandbox::registerComponents(types);
		return types;
	}

	bool writeDemoMaterials(const std::filesystem::path& folder)
	{
		// The floor: a surface of the sandbox, the others use the one of the engine.
		MaterialData floor;
		floor.surface = "Floor";
		floor.values = {
			{ "tileColor", color(0.62f, 0.60f, 0.57f).xyz() },
			{ "tileRoughness", 0.35f },
			{ "jointColor", color(0.25f, 0.24f, 0.23f).xyz() },
			{ "tiles", 16.0f },
		};
		floor.images = { { "tileNormals", "TileNormals.png", false } };

		MaterialData crate = standard(Vec4(1.0f, 1.0f, 1.0f, 1.0f), 0.0f, 0.7f);
		crate.images = { { "baseColorMap", "Crate.png", true } };

		// It gives out 800 lumens: over its surface, 800 / (pi * 4 * pi * 0.05^2) is about 8000 cd/m2.
		MaterialData bulb = standard(Vec4(0.0f, 0.0f, 0.0f, 1.0f), 0.0f, 1.0f);
		bulb.values.push_back({ "emissive", warmColor() * 8000.0f });

		if (!writeMaterial(folder, "Floor", floor) || !writeMaterial(folder, "Crate", crate) || !writeMaterial(folder, "Bulb", bulb)
			|| !writeMaterial(folder, "Torch", standard(color(0.2f, 0.2f, 0.22f), 0.0f, 0.4f)))
			return false;	// logged

		for (int i = 0; i < kSpheres; ++i)
		{
			const float roughness = 0.15f + 0.15f * static_cast<float>(i);
			if (!writeMaterial(folder, std::format("Plastic{}", i + 1), standard(color(0.75f, 0.12f, 0.10f), 0.0f, roughness))
				|| !writeMaterial(folder, std::format("Gold{}", i + 1), standard(color(1.0f, 0.86f, 0.57f), 1.0f, roughness)))
				return false;
		}
		return true;
	}

	bool makeDemo(Scene& scene, lattice::asset::AssetManager& assets)
	{
		addCamera(scene);
		addObjects(scene);
		if (!addCar(scene, assets)
			|| !addModel(scene, assets, "Spot.lmotif", Vec3(-2.6f, 0.368f, 1.7f), 150.0f, 1.0f)	// its origin is at its middle
			|| !addModel(scene, assets, "Fern.lmotif", Vec3(2.4f, 0.0f, 1.8f), 0.0f, 0.8f))
			return false;
		addLights(scene);
		return true;
	}

	bool writeDemo(lattice::asset::AssetManager& assets, const std::filesystem::path& folder)
	{
		if (!writeDemoMaterials(folder))
			return false;
		Scene scene;	// without a Renderer: its components only keep the names
		if (!makeDemo(scene, assets))
			return false;
		return lattice::asset::saveSceneFile(folder / kDemoFile, lattice::asset::captureScene(scene, demoTypes()));
	}

	bool openDemo(Scene& scene, const std::filesystem::path& file)
	{
		const std::optional<lattice::asset::SceneData> data = lattice::asset::loadSceneFile(file);
		if (!data)
			return false;	// logged
		lattice::asset::buildScene(*data, scene, demoTypes());
		return true;
	}
}
