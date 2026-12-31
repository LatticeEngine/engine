#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "DemoScene.h"
#include "Engine/Application.h"
#include "LiveComponent.h"
#include "Logging/LogHistory.h"
#include "Logging/Logger.h"
#include "Logging/Sink/HistorySink.h"
#include "Math/Color.h"
#include "Math/MathsGeneral.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "Platform/Event.h"
#include "Platform/Platform.h"
#include "Platform/Window.h"
#include "RHI/Backend.h"
#include "Renderer/Camera.h"
#include "Renderer/Light.h"
#include "Renderer/Renderer.h"
#include "SandboxComponents.h"
#include "Scene/Component.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Node.h"
#include "Scene/Transform.h"
#include "UI/Button.h"
#include "UI/LogView.h"
#include "UI/Panel.h"
#include "UI/Pinned.h"
#include "UI/Stack.h"
#include "UI/Text.h"

// The demo of ADR-0021, step 12: a floor, a crate and spheres from polished to matte, lit by
// the sun, a bulb that goes around and a torch that sweeps; the last two are
// seen once the sun is down. Three models loaded from files with their materials (ADR-0026), one per format: a toy
// car (glTF) drives around them, between a cow (OBJ) and ferns (FBX), whose leaves are holes in an image. The
// scene is a file, which DemoScene writes and opens.
//
// Drag with the left button to turn around the scene, wheel to come closer, 1, 2 and 3 to turn
// the sun, the bulb and the torch on or off, 4 to stop and start the automatic exposure, 5 to turn the
// anti-aliasing on or off, 6 to draw the scene at 100, 67 or 50 % of the window, 7 to turn the sharpness
// on or off, 8 the shadows, 9 the screen reflections, 0 the panel in the corner, whose button turns the sun on or off, F1 the log
// over the lower half of the window, Up and Down to move the sun, Escape to quit.
//
// Started with -d3d12 or -vulkan, it uses this graphics API.
//
// lattice_app_live is the same program, but Game/Game.cpp turns the crate: SANDBOX_GAME is the name of its DLL.

namespace
{
	using lattice::math::Quat;
	using lattice::math::toRadians;
	using lattice::renderer::AntiAliasing;
	using lattice::renderer::Camera;
	using lattice::renderer::ExposureMode;
	using lattice::renderer::Light;
	using lattice::scene::Component;
	using lattice::scene::Node;

	// Shows the frames and the fixed steps per second in the title of the window, the anti-aliasing and the shadows.
	class TitleStats final : public Component
	{
	public:
		// They must all outlive the component.
		TitleStats(lattice::platform::Window& window, const Camera& camera, const lattice::renderer::Renderer& renderer)
			: _window(&window), _camera(&camera), _renderer(&renderer) {}

		// Of the last second.
		[[nodiscard]] float framesPerSecond() const { return _framesPerSecond; }

		void fixedUpdate(float /*fixedDeltaTime*/) override { ++_steps; }

		void update(float deltaTime) override
		{
			++_frames;
			_elapsed += deltaTime;
			if (_elapsed < 1.0f)	// once per second, not every frame
				return;
			_framesPerSecond = static_cast<float>(_frames) / _elapsed;
			const std::string antiAliasing = _camera->antiAliasing() == AntiAliasing::None ? "no anti-aliasing"
				: std::format("scene at {:.0f} %, sharpness {}", _camera->renderScale() * 100.0f, _camera->sharpness());
			const lattice::renderer::RenderStats& stats = _renderer->stats();
			std::string shadows = stats.shadowPages == 0 ? "no shadows" : std::format("{} shadow pages", stats.shadowPages);
			if (stats.shadowCoarser > 0)	// the pool is too small
				shadows += std::format(", {} levels coarser", stats.shadowCoarser);
			const std::string_view reflections = _renderer->reflectionSettings().screen ? "screen reflections" : "sky reflections";
			_window->setTitle(std::format("Lattice Sandbox | {:.0f} FPS | {:.0f} fixed steps/s | {} | {} | {}", _framesPerSecond, _steps / _elapsed, antiAliasing, shadows, reflections));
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
		float _framesPerSecond = 0.0f;
	};

	class SandboxApp final : public lattice::engine::Application
	{
	public:
		// writeFolder: where to write the files of the scene, then stop. Empty to open it.
		// history: the messages of the log, that F1 shows.
		SandboxApp(const lattice::engine::ApplicationDesc& desc, std::filesystem::path writeFolder, std::shared_ptr<const lattice::logging::LogHistory> history)
			: Application(desc), _writeFolder(std::move(writeFolder)), _history(std::move(history)) {}

	protected:
		void onStartup() override
		{
			logComponentTypes();
			if (!_writeFolder.empty())
			{
				if (sandbox::writeDemo(assets(), _writeFolder))
					LATTICE_LOG_INFO(Core, "The scene was written in {}", _writeFolder.string());
				requestQuit();
				return;
			}

			if (!sandbox::openDemo(scene(), lattice::platform::executableDirectory() / "assets" / sandbox::kDemoFile))
			{
				requestQuit();	// the reason is in the log
				return;
			}
			if (Node* camera = scene().root().findChild("camera"))
				_camera = camera->getComponent<Camera>();
			if (_camera != nullptr)
				_stats = &_camera->node().addComponent<TitleStats>(window(), *_camera, renderer());
			makePanel();
			makeLog();
#ifdef SANDBOX_GAME
			// The game turns the crate, not the sandbox.
			if (Node* crate = scene().root().findChild("crate"))
			{
				if (sandbox::Spin* spin = crate->getComponent<sandbox::Spin>())
					crate->removeComponent(*spin);
				const std::filesystem::path folder = lattice::platform::executableDirectory();
				_crateSpin.emplace(folder / SANDBOX_GAME, folder / "loaded", scene(), crate->handle(), "Spin");
			}
#endif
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
			case Key::Num0: _panel->setVisible(!_panel->isVisible()); break;
			case Key::F1: _log->setVisible(!_log->isVisible()); break;
			default: break;
			}
		}

		// Once per frame, after the updates: no component is running, so one can be destroyed.
		void onRender(float /*alpha*/) override
		{
#ifdef SANDBOX_GAME
			if (_crateSpin && _crateSpin->update())
				LATTICE_LOG_INFO(Core, "The game was loaded: the crate has a new Spin");
#endif
			updatePanel();
		}

	private:
		// What the editor will be able to add to a node, with the fields of each.
		void logComponentTypes()
		{
			const lattice::scene::ComponentTypes types = sandbox::demoTypes();
			for (const lattice::scene::ComponentType& type : types.all())
				LATTICE_LOG_INFO(Core, "{}", lattice::scene::summary(type));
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

		// The panel in the corner, as widgets that stay (ADR-0029, section 7).
		void makePanel()
		{
			_panel = &widgets().addChild<lattice::ui::Pinned>(lattice::ui::Corner::TopLeft, 24.0f).addChild<lattice::ui::Panel>(screenColor(0.10f, 0.12f, 0.16f, 0.75f));
			auto& column = _panel->addChild<lattice::ui::Column>(lattice::ui::StackSpace{ .padding = 12.0f, .between = 8.0f });
			_frameRate = &column.addChild<lattice::ui::Text>(font(), "0 FPS", lattice::ui::TextStyle{ .size = 18.0f });
			_sunButton = &column.addChild<lattice::ui::Button>(font(), "Sun: off", [this] { toggle("sun"); });
		}

		// The log, over the lower half of the window (ADR-0029, section 11). Hidden until F1.
		void makeLog()
		{
			_log = &widgets().addChild<lattice::ui::Column>();
			_log->addChild<lattice::ui::Widget>().setFilling(true);	// the upper half: nothing, the clicks go through it
			auto& panel = _log->addChild<lattice::ui::Panel>(screenColor(0.06f, 0.07f, 0.09f, 0.88f));
			panel.setFilling(true);
			panel.addChild<lattice::ui::LogView>(font(), _history);
			_log->setVisible(false);
		}

		// What the panel says, each frame: the key 1 turns the sun off too.
		void updatePanel()
		{
			if (_panel == nullptr)
				return;
			if (_stats != nullptr)
				_frameRate->setText(std::format("{:.0f} FPS", _stats->framesPerSecond()));
			const Node* sun = scene().root().findChild("sun");
			_sunButton->setText(sun != nullptr && sun->activeSelf() ? "Sun: on" : "Sun: off");
		}

		// A colour as it is picked on the screen, made linear for the engine.
		static lattice::math::Vec4 screenColor(float red, float green, float blue, float alpha)
		{
			return lattice::math::srgbToLinear(lattice::math::Vec4(red, green, blue, alpha));
		}

		Camera* _camera = nullptr;	// belongs to the scene
		const TitleStats* _stats = nullptr;	// belongs to the scene too
		// These belong to widgets().
		lattice::ui::Panel* _panel = nullptr;
		lattice::ui::Text* _frameRate = nullptr;
		lattice::ui::Button* _sunButton = nullptr;
		lattice::ui::Widget* _log = nullptr;
#ifdef SANDBOX_GAME
		std::optional<sandbox::LiveComponent> _crateSpin;	// destroyed before the scene, which belongs to Application
#endif
		bool _hasShadows = true;
		float _sunHeight = 25.0f;	// above the horizon, in degrees
		std::filesystem::path _writeFolder;	// empty: opens the scene
		std::shared_ptr<const lattice::logging::LogHistory> _history;
	};
}

int main(int argc, char** argv)
{
	// Before anything else: the log on the screen has every message.
	const auto history = std::make_shared<lattice::logging::LogHistory>();
	lattice::Logger::getInstance().addSink(std::make_unique<lattice::logging::HistorySink>(history));

	lattice::engine::ApplicationDesc desc;
	desc.logName = "lattice_app";	// log/lattice_app_<date>_<time>.log, next to the executable
	desc.window.title = "Lattice Sandbox";
	// -d3d12 or -vulkan: the command line wins over the code (ADR-0016, section 4).
	if (const auto backend = lattice::rhi::parseBackend(std::span<const char* const>(argv, static_cast<std::size_t>(argc))))
		desc.backend = *backend;

	// -write <folder>: see DemoScene.h.
	std::filesystem::path writeFolder;
	for (int i = 1; i + 1 < argc; ++i)
		if (std::string_view(argv[i]) == "-write")
			writeFolder = argv[i + 1];

	SandboxApp app(desc, std::move(writeFolder), history);
	return app.run();
}
