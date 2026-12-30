#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

#include "Asset/AssetManager.h"
#include "Asset/Motif.h"
#include "Engine/Application.h"
#include "Engine/ImageTexture.h"
#include "Image/Image.h"
#include "LiveComponent.h"
#include "Logging/Logger.h"
#include "Math/Color.h"
#include "Math/MathsGeneral.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "Platform/Event.h"
#include "Platform/Input.h"
#include "Platform/Platform.h"
#include "Platform/Window.h"
#include "RHI/Backend.h"
#include "RHI/Handle.h"
#include "Renderer/Camera.h"
#include "Renderer/Light.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/RegisterComponents.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"
#include "Renderer/Sky.h"
#include "Scene/Component.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Node.h"
#include "Scene/Transform.h"

// The demo of ADR-0021, step 12: a floor, a crate and spheres from polished to matte, lit by
// the sun, a bulb that goes around and a torch that sweeps; the last two are
// seen once the sun is down. Three models loaded from files with their materials (ADR-0026), one per format: a toy
// car (glTF) drives around them, between a cow (OBJ) and ferns (FBX), whose leaves are holes in an image. It describes
// a scene and draws nothing.
//
// Drag with the left button to turn around the scene, wheel to come closer, 1, 2 and 3 to turn
// the sun, the bulb and the torch on or off, 4 to stop and start the automatic exposure, 5 to turn the
// anti-aliasing on or off, 6 to draw the scene at 100, 67 or 50 % of the window, 7 to turn the sharpness
// on or off, 8 the shadows, 9 the screen reflections, Up and Down to move the sun, Escape to quit.
//
// Started with -d3d12 or -vulkan, it uses this graphics API.
//
// lattice_app_live is the same program, but Game/Game.cpp turns the crate: SANDBOX_GAME is the name of its DLL.

namespace
{
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::math::toRadians;
	using lattice::renderer::AntiAliasing;
	using lattice::renderer::Camera;
	using lattice::renderer::ExposureMode;
	using lattice::renderer::Light;
	using lattice::renderer::LightType;
	using lattice::renderer::MaterialHandle;
	using lattice::renderer::MeshComponent;
	using lattice::renderer::MeshHandle;
	using lattice::renderer::Sky;
	using lattice::scene::Component;
	using lattice::scene::Node;
	using lattice::scene::Transform;

	constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;

	// A colour picked on screen, as the engine wants it.
	Vec4 color(float red, float green, float blue)
	{
		return lattice::math::srgbToLinear(Vec4(red, green, blue, 1.0f));
	}

	// Something that moves at each fixed step, drawn smoothly between two (ADR-0021, section 11).
	class Motion : public Component
	{
	public:
		using Requires = std::tuple<Transform>;

		// How long a whole cycle takes, in seconds.
		explicit Motion(float period) : _period(period) {}

		void onAttach() override { node().transform()->setInterpolated(true); }

		void fixedUpdate(float fixedDeltaTime) override
		{
			_angle = std::fmod(_angle + fixedDeltaTime / _period * kTurn, kTurn);
			move(*node().transform(), _angle);
		}

	protected:
		// angle goes from 0 to a whole turn during a cycle.
		virtual void move(Transform& transform, float angle) = 0;

	private:
		float _period;
		float _angle = 0.0f;
	};

	// Turns on itself.
	class Spin final : public Motion
	{
	public:
		using Motion::Motion;

	protected:
		void move(Transform& transform, float angle) override
		{
			transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, angle));
		}
	};

	// Goes around a point, on a flat ellipse.
	class GoAround final : public Motion
	{
	public:
		GoAround(float period, const Vec3& center, float radiusX, float radiusZ)
			: Motion(period), _center(center), _radiusX(radiusX), _radiusZ(radiusZ) {}

	protected:
		void move(Transform& transform, float angle) override
		{
			transform.setPosition(_center + Vec3(std::cos(angle) * _radiusX, 0.0f, std::sin(angle) * _radiusZ));
		}

	private:
		Vec3 _center;
		float _radiusX;
		float _radiusZ;
	};

	// Drives around the middle of the scene, facing where it goes.
	class Drive final : public Motion
	{
	public:
		Drive(float period, float radius) : Motion(period), _radius(radius) {}

	protected:
		void move(Transform& transform, float angle) override
		{
			transform.setPosition(Vec3(std::cos(angle), 0.0f, std::sin(angle)) * _radius);
			transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, -angle));
		}

	private:
		float _radius;
	};

	// Rolls forwards, like a wheel.
	class Roll final : public Motion
	{
	public:
		using Motion::Motion;

	protected:
		void move(Transform& transform, float angle) override
		{
			transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_X, angle));
		}
	};

	// Looks from one side to the other. Angles in radians.
	class Sweep final : public Motion
	{
	public:
		Sweep(float period, float pitch, float yaw, float width)
			: Motion(period), _pitch(pitch), _yaw(yaw), _width(width) {}

	protected:
		void move(Transform& transform, float angle) override
		{
			transform.setRotation(Quat::fromEuler(_pitch, _yaw + std::sin(angle) * _width, 0.0f));
		}

	private:
		float _pitch;
		float _yaw;
		float _width;
	};

	// Turns the camera around the scene: slowly by itself, until the mouse takes over.
	class Orbit final : public Component
	{
	public:
		using Requires = std::tuple<Transform>;

		// input must outlive the component.
		explicit Orbit(const lattice::platform::Input& input) : _input(&input) {}

		void update(float deltaTime) override
		{
			if (_input->isMouseButtonDown(lattice::platform::MouseButton::Left))
			{
				_byItself = false;
				_yaw += _input->mouseDelta().x * kRadiansPerPixel;
				_pitch += _input->mouseDelta().y * kRadiansPerPixel;
			}
			if (_byItself)
				_yaw += deltaTime * kTurn / kSecondsPerTurn;
			_yaw = std::fmod(_yaw, kTurn);
			_pitch = std::clamp(_pitch, toRadians(3.0f), toRadians(85.0f));	// above the floor
			_distance = std::clamp(_distance * std::pow(0.9f, _input->wheelDelta()), 2.5f, 15.0f);

			const Quat rotation = Quat::fromEuler(_pitch, _yaw, 0.0f);
			const Vec3 forward = rotation.toRotationMatrix()[2];	// the image of +Z
			node().transform()->setRotation(rotation);
			node().transform()->setPosition(Vec3(0.0f, 0.5f, 0.0f) - forward * _distance);
		}

	private:
		static constexpr float kRadiansPerPixel = 0.005f;
		static constexpr float kSecondsPerTurn = 45.0f;

		const lattice::platform::Input* _input;
		bool _byItself = true;
		float _yaw = 0.0f;
		float _pitch = toRadians(12.0f);
		float _distance = 6.5f;
	};

	// Shows the frames and the fixed steps per second in the title of the window, the anti-aliasing and the shadows.
	class TitleStats final : public Component
	{
	public:
		// They must all outlive the component.
		TitleStats(lattice::platform::Window& window, const Camera& camera, const lattice::renderer::Renderer& renderer)
			: _window(&window), _camera(&camera), _renderer(&renderer) {}

		void fixedUpdate(float /*fixedDeltaTime*/) override { ++_steps; }

		void update(float deltaTime) override
		{
			++_frames;
			_elapsed += deltaTime;
			if (_elapsed < 1.0f)	// once per second, not every frame
				return;
			const std::string antiAliasing = _camera->antiAliasing() == AntiAliasing::None ? "no anti-aliasing"
				: std::format("scene at {:.0f} %, sharpness {}", _camera->renderScale() * 100.0f, _camera->sharpness());
			const lattice::renderer::RenderStats& stats = _renderer->stats();
			std::string shadows = stats.shadowPages == 0 ? "no shadows" : std::format("{} shadow pages", stats.shadowPages);
			if (stats.shadowCoarser > 0)	// the pool is too small
				shadows += std::format(", {} levels coarser", stats.shadowCoarser);
			const std::string_view reflections = _renderer->reflectionSettings().screen ? "screen reflections" : "sky reflections";
			_window->setTitle(std::format("Lattice Sandbox | {:.0f} FPS | {:.0f} fixed steps/s | {} | {} | {}", _frames / _elapsed, _steps / _elapsed, antiAliasing, shadows, reflections));
			_frames = 0;
			_steps = 0;
			_elapsed = 0.0f;
		}

	private:
		lattice::platform::Window* _window;
		const Camera* _camera;
		const lattice::renderer::Renderer* _renderer;
		int _frames = 0;
		int _steps = 0;
		float _elapsed = 0.0f;
	};

	class SandboxApp final : public lattice::engine::Application
	{
	public:
		using Application::Application;

	protected:
		void onStartup() override
		{
			logComponentTypes();
			const lattice::rhi::TextureHandle crateImage = loadTexture("Crate.png", lattice::image::ColorSpace::Srgb);
			const lattice::rhi::TextureHandle tileNormals = loadTexture("TileNormals.png", lattice::image::ColorSpace::Linear);
			if (crateImage.isNull() || tileNormals.isNull())
			{
				requestQuit();	// the reason is in the log
				return;
			}

			makeCamera();
			_camera->node().addComponent<TitleStats>(window(), *_camera, renderer());
			makeObjects(crateImage, tileNormals);
			makeCar();
			placeModel("Spot.lmotif", Vec3(-2.6f, 0.368f, 1.7f), 150.0f, 1.0f);	// its origin is at its middle
			placeModel("Fern.lmotif", Vec3(2.4f, 0.0f, 1.8f), 0.0f, 0.8f);
			makeLights();
		}

		void onShutdown() override
		{
			// The renderer owns the meshes and the materials, but not the textures they read.
			for (const MaterialHandle material : _texturedMaterials)
				renderer().destroy(material);
			for (const lattice::rhi::TextureHandle texture : _textures)
				device().destroy(texture);
		}

		void onEvent(const lattice::platform::Event& event) override
		{
			using lattice::platform::Key;
			const auto* pressed = std::get_if<lattice::platform::KeyPressed>(&event);
			if (pressed == nullptr)
				return;
			if (pressed->key == Key::Up || pressed->key == Key::Down)
				moveSun(pressed->key == Key::Up ? 1.0f : -1.0f);	// goes on while the key is held
			if (pressed->repeat)
				return;
			switch (pressed->key)
			{
			case Key::Escape: requestQuit(); break;
			case Key::Num1: toggle("sun"); break;
			case Key::Num2: toggle("bulb"); break;
			case Key::Num3: toggle("torch"); break;
			case Key::Num4: toggleExposure(); break;
			case Key::Num5: toggleAntiAliasing(); break;
			case Key::Num6: changeScale(); break;
			case Key::Num7: toggleSharpness(); break;
			case Key::Num8: toggleShadows(); break;
			case Key::Num9: toggleReflections(); break;
			default: break;
			}
		}

#ifdef SANDBOX_GAME
		// Once per frame, after the updates: no component is running, so one can be destroyed.
		void onRender(float /*alpha*/) override
		{
			if (_crateSpin && _crateSpin->update())
				LATTICE_LOG_INFO(Core, "The game was loaded: the crate has a new Spin");
		}
#endif

	private:
		// What the editor will be able to add to a node, with the fields of each.
		void logComponentTypes()
		{
			lattice::scene::ComponentTypes types;
			lattice::scene::registerComponents(types);
			lattice::renderer::registerComponents(types);
			for (const lattice::scene::ComponentType& type : types.all())
				LATTICE_LOG_INFO(Core, "{}", lattice::scene::summary(type));
		}

		void makeCamera()
		{
			Node& node = scene().createNode("camera");
			Camera& camera = node.addComponent<Camera>();
			camera.setExposure(3.5f);	// of a room, until the first measure
			camera.setExposureMode(ExposureMode::Automatic);	// follows the lights
			_camera = &camera;
			node.addComponent<Orbit>(input());
		}

		void makeObjects(lattice::rhi::TextureHandle crateImage, lattice::rhi::TextureHandle tileNormals)
		{
			// The floor: a surface of the sandbox, the others use the one of the engine.
			const MaterialHandle floor = renderer().createMaterial({ "Floor", "Floor" });
			_texturedMaterials.push_back(floor);
			if (lattice::renderer::Material* material = renderer().material(floor))
			{
				material->set("tileColor", color(0.62f, 0.60f, 0.57f).xyz());
				material->set("tileRoughness", 0.35f);
				material->set("jointColor", color(0.25f, 0.24f, 0.23f).xyz());
				material->set("tiles", 16.0f);
				material->setTexture("tileNormals", tileNormals);
			}
			scene().createNode("floor").addComponent<MeshComponent>(
				renderer().createMesh(lattice::renderer::makePlane(12.0f, 12.0f), "Floor"), floor);

			const MaterialHandle wood = makeMaterial("Crate", Vec4(1.0f, 1.0f, 1.0f, 1.0f), 0.0f, 0.7f);
			_texturedMaterials.push_back(wood);
			if (lattice::renderer::Material* material = renderer().material(wood))
				material->setTexture("baseColorMap", crateImage);
			_cube = renderer().createMesh(lattice::renderer::makeCube(), "Cube");
			Node& crate = scene().createNode("crate");
			crate.addComponent<Transform>(Vec3(0.0f, 0.5f, 1.5f));
			crate.addComponent<MeshComponent>(_cube, wood);
#ifdef SANDBOX_GAME
			const std::filesystem::path folder = lattice::platform::executableDirectory();
			_crateSpin.emplace(folder / SANDBOX_GAME, folder / "loaded", scene(), crate.handle(), "Spin");
#else
			crate.addComponent<Spin>(12.0f);
#endif

			// Two rows of spheres, from polished on the left to matte on the right: plastic, then gold.
			_sphere = renderer().createMesh(lattice::renderer::makeSphere(0.4f, 32, 16), "Sphere");
			constexpr int kCount = 5;
			for (int i = 0; i < kCount; ++i)
			{
				const float roughness = 0.15f + 0.15f * static_cast<float>(i);
				const float x = static_cast<float>(i - kCount / 2);
				makeSphere(Vec3(x, 0.4f, 0.0f), makeMaterial("Plastic", color(0.75f, 0.12f, 0.10f), 0.0f, roughness));
				makeSphere(Vec3(x, 0.4f, -1.2f), makeMaterial("Gold", color(1.0f, 0.86f, 0.57f), 1.0f, roughness));
			}
		}

		void makeCar()
		{
			const lattice::asset::MotifRef motif = assets().loadMotif("Car.lmotif");
			if (motif == nullptr)
				return;	// the reason is in the log
			constexpr float kSecondsPerLap = 24.0f;
			constexpr float kLapRadius = 4.4f;
			constexpr float kWheelRadius = 0.17f;
			Node& car = motif->instantiate(scene());
			car.addComponent<Drive>(kSecondsPerLap, kLapRadius);
			for (const std::string_view name : { "WheelFrontLeft", "WheelFrontRight", "WheelBackLeft", "WheelBackRight" })
				if (Node* wheel = car.findChild(name))
					wheel->addComponent<Roll>(kSecondsPerLap * kWheelRadius / kLapRadius);	// without sliding
		}

		// A model that does not move. yaw is in degrees.
		void placeModel(const char* file, const Vec3& position, float yaw, float scale)
		{
			const lattice::asset::MotifRef motif = assets().loadMotif(file);
			if (motif == nullptr)
				return;	// the reason is in the log
			Transform& transform = *motif->instantiate(scene()).transform();
			transform.setPosition(position);
			transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, toRadians(yaw)));
			transform.setScale(Vec3(scale, scale, scale));
		}

		void makeLights()
		{
			scene().createNode("sky").addComponent<Sky>();
			Node& sun = scene().createNode("sun");
			sun.addComponent<Transform>();
			sun.addComponent<Light>(LightType::Directional).setIntensity(120'000.0f);	// above the air, which gives it its colour
			moveSun(0.0f);

			// A bulb of 60 W, with a small sphere of 5 cm to see it. It gives out 800 lumens: over its
			// surface, 800 / (pi * 4 * pi * 0.05^2) is about 8000 cd/m2.
			const Vec3 warm = color(1.0f, 0.85f, 0.65f).xyz();
			Node& bulb = scene().createNode("bulb");
			bulb.addComponent<Transform>();
			bulb.addComponent<GoAround>(10.0f, Vec3(0.0f, 1.6f, 0.2f), 2.2f, 1.6f);
			Light& bulbLight = bulb.addComponent<Light>(LightType::Point);
			bulbLight.setIntensity(800.0f);
			bulbLight.setColor(warm);
			bulbLight.setRange(8.0f);
			const MaterialHandle glass = makeMaterial("Bulb", Vec4(0.0f, 0.0f, 0.0f, 1.0f), 0.0f, 1.0f);
			if (lattice::renderer::Material* material = renderer().material(glass))
				material->set("emissive", warm * 8000.0f);
			Node& glow = scene().createNode("glow", bulb);
			glow.addComponent<Transform>().setScale(Vec3(0.125f, 0.125f, 0.125f));
			glow.addComponent<MeshComponent>(_sphere, glass).setCastsShadows(false);	// the light is inside

			// A torch on the left, which sweeps over the spheres.
			Node& torch = scene().createNode("torch");
			torch.addComponent<Transform>(Vec3(-3.5f, 1.5f, -2.8f));
			torch.addComponent<Sweep>(8.0f, toRadians(20.0f), toRadians(50.0f), toRadians(25.0f));
			Light& torchLight = torch.addComponent<Light>(LightType::Spot);
			torchLight.setIntensity(1000.0f);
			torchLight.setColor(color(0.85f, 0.92f, 1.0f).xyz());
			torchLight.setRange(10.0f);
			torchLight.setAngles(toRadians(10.0f), toRadians(16.0f));
			Node& body = scene().createNode("body", torch);
			body.addComponent<Transform>(Vec3(0.0f, 0.0f, -0.15f)).setScale(Vec3(0.08f, 0.08f, 0.3f));
			body.addComponent<MeshComponent>(_cube, makeMaterial("Torch", color(0.2f, 0.2f, 0.22f), 0.0f, 0.4f));
		}

		void makeSphere(const Vec3& position, MaterialHandle material)
		{
			Node& node = scene().createNode("sphere");
			node.addComponent<Transform>(position);
			node.addComponent<MeshComponent>(_sphere, material);
		}

		MaterialHandle makeMaterial(std::string_view name, const Vec4& baseColor, float metallic, float roughness)
		{
			const MaterialHandle handle = renderer().createStandardMaterial(name);
			if (lattice::renderer::Material* material = renderer().material(handle))
			{
				material->set("baseColor", baseColor);
				material->set("metallic", metallic);
				material->set("roughness", roughness);
			}
			return handle;
		}

		// A texture from assets/, with its mipmaps; a null handle if it fails.
		lattice::rhi::TextureHandle loadTexture(const std::string& file, lattice::image::ColorSpace colorSpace)
		{
			std::optional<lattice::image::Image> image = lattice::image::loadImage(
				lattice::platform::executableDirectory() / "assets" / file, colorSpace);
			if (!image)
				return {};
			lattice::image::generateMips(*image);
			const lattice::rhi::TextureHandle texture = lattice::engine::createTexture(device(), *image, file);
			_textures.push_back(texture);
			return texture;
		}

		// Turns a node of the root on or off, with its children.
		void toggle(std::string_view name)
		{
			if (Node* node = scene().root().findChild(name))
				node->setActive(!node->activeSelf());
		}

		// degrees is added to its height above the horizon.
		void moveSun(float degrees)
		{
			_sunHeight = std::clamp(_sunHeight + degrees, -20.0f, 90.0f);
			if (Node* sun = scene().root().findChild("sun"))
				sun->transform()->setRotation(Quat::fromEuler(toRadians(_sunHeight), toRadians(150.0f), 0.0f));
		}

		void toggleExposure()
		{
			if (_camera != nullptr)
				_camera->setExposureMode(_camera->exposureMode() == ExposureMode::Manual ? ExposureMode::Automatic : ExposureMode::Manual);
		}

		void toggleAntiAliasing()
		{
			if (_camera != nullptr)
				_camera->setAntiAliasing(_camera->antiAliasing() == AntiAliasing::None ? AntiAliasing::Temporal : AntiAliasing::None);
		}

		// 100 %, 67 %, 50 %, and again. The title of the window shows it.
		void changeScale()
		{
			if (_camera != nullptr)
				_camera->setRenderScale(_camera->renderScale() == 1.0f ? 0.67f : _camera->renderScale() == 0.67f ? 0.5f : 1.0f);
		}

		void toggleSharpness()
		{
			if (_camera != nullptr)
				_camera->setSharpness(_camera->sharpness() == 0.0f ? 0.3f : 0.0f);
		}

		// Those of the three lights together, even of one that is off.
		void toggleShadows()
		{
			_hasShadows = !_hasShadows;
			for (const std::string_view name : { "sun", "bulb", "torch" })
				if (Node* node = scene().root().findChild(name))
					if (Light* light = node->getComponent<Light>())
						light->setCastsShadows(_hasShadows);
		}

		// The objects reflect the sky, with or without the other objects.
		void toggleReflections()
		{
			lattice::renderer::ReflectionSettings settings = renderer().reflectionSettings();
			settings.screen = !settings.screen;
			renderer().setReflectionSettings(settings);
		}

		Camera* _camera = nullptr;	// belongs to the scene
#ifdef SANDBOX_GAME
		std::optional<sandbox::LiveComponent> _crateSpin;	// destroyed before the scene, which belongs to Application
#endif
		bool _hasShadows = true;
		float _sunHeight = 25.0f;	// above the horizon, in degrees
		MeshHandle _cube;
		MeshHandle _sphere;
		std::vector<MaterialHandle> _texturedMaterials;
		std::vector<lattice::rhi::TextureHandle> _textures;
	};
}

int main(int argc, char** argv)
{
	lattice::engine::ApplicationDesc desc;
	desc.logName = "lattice_app";	// log/lattice_app_<date>_<time>.log, next to the executable
	desc.window.title = "Lattice Sandbox";
	// -d3d12 or -vulkan: the command line wins over the code (ADR-0016, section 4).
	if (const auto backend = lattice::rhi::parseBackend(std::span<const char* const>(argv, static_cast<std::size_t>(argc))))
		desc.backend = *backend;

	SandboxApp app(desc);
	return app.run();
}
