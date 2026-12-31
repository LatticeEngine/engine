#include "Engine/Application.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <thread>
#include <variant>
#include <filesystem>
#include <vector>

#include "Logging/LogFile.h"
#include "Logging/Logger.h"
#include "Platform/Platform.h"
#include "RHI/CreateDevice.h"
#include "RHI/Texture.h"

namespace lattice::engine {
	namespace {
		// The folder of the logs in directory. Empty if directory is: "log" alone would be in the current directory.
		std::filesystem::path logFolder(const std::filesystem::path& directory)
		{
			return directory.empty() ? std::filesystem::path() : directory / "log";
		}
	}

	Application::Application(const ApplicationDesc& desc)
		: _desc(desc)
		, _window(platform::Window::create(desc.window))
		, _stepper(desc.fixedTimeStep, desc.maxFixedStepsPerFrame)
	{
		_time.fixedDeltaTime = static_cast<float>(desc.fixedTimeStep);

		if (!desc.logName.empty())
		{
			// The best folder first. Before the first message below, so that the file has them all.
			const std::vector<std::filesystem::path> folders{ logFolder(platform::executableDirectory()), logFolder(platform::userDataDirectory(desc.logName)) };
			const std::filesystem::path log = logging::startLogFile(folders, desc.logName, std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));

			if (log.empty())
				LATTICE_LOG_WARN(Core, "No folder accepts the log file");
			else
				LATTICE_LOG_INFO(Core, "Log file: {}", log.string());
		}

		// Each step needs the one before: the first failure stops, and run() returns 1.
		if (!_window) {
			LATTICE_LOG_ERROR(Core, "Application: the window could not be created");
			return;
		}

		// createDevice logs why it fails.
		_device = rhi::createDevice(desc.backend, *_window);
		if (!_device)
			return;

		_swapChain = _device->createSwapChain(*_window);
		if (!_swapChain) {
			LATTICE_LOG_ERROR(Renderer, "Application: the swap chain could not be created");
			return;
		}

		if (!createDepthBuffer()) {
			LATTICE_LOG_ERROR(Renderer, "Application: the depth buffer could not be created");
			return;
		}

		_commandList = _device->createCommandList();
		if (!_commandList) {
			LATTICE_LOG_ERROR(Renderer, "Application: the command list could not be created");
			return;
		}

		// Copied there by lattice_add_surfaces. load says why it fails.
		_font = ui::Font::load(platform::executableDirectory() / "fonts" / "Roboto-Regular.ttf");
		if (!_font)
			return;
		_painter = std::make_unique<ui::Painter>(*_device, _swapChain->format());

		// Before onStartup, for the components the game adds there.
		_renderer = std::make_unique<renderer::Renderer>(*_device, renderer::RendererDesc{ _swapChain->format(), depthFormat(), desc.keepsTriangles });
		_scene.addSystem(*_renderer);
		_assets = std::make_unique<asset::AssetManager>(*_device, *_renderer, platform::executableDirectory() / "assets");
		_scene.addSystem<renderer::AssetSource>(*_assets);
		_scene.addSystem(_input);
	}

	Application::~Application()
	{
		// The GPU may still run the last frames: the list and the swap chain must not go before.
		if (_device)
			_device->waitIdle();
	}

	int Application::run()
	{
		// The renderer is created after them: if it exists, everything before it does.
		if (!_renderer)
			return 1;

		onStartup();

		_clock.reset();
		_stepper.reset();

		while (!_quitRequested)
			runFrame();

		onShutdown();

		return 0;
	}

	void Application::requestQuit() noexcept 
	{
		_quitRequested = true;
	}

	[[nodiscard]] platform::Window& Application::window() noexcept
	{
		return *_window;
	}

	[[nodiscard]] const platform::Input& Application::input() const noexcept
	{
		return _input;
	}

	[[nodiscard]] const core::Time& Application::time() const noexcept
	{
		return _time;
	}

	[[nodiscard]] scene::Scene& Application::scene() noexcept
	{
		return _scene;
	}

	renderer::Renderer& Application::renderer() noexcept
	{
		return *_renderer;
	}

	asset::AssetManager& Application::assets() noexcept
	{
		return *_assets;
	}

	ui::Widget& Application::widgets() noexcept
	{
		return _interface.root();
	}

	ui::DrawList& Application::ui() noexcept
	{
		return _ui;
	}

	ui::GlyphAtlas& Application::glyphs() noexcept
	{
		return _glyphs;
	}

	const ui::Font& Application::font() const noexcept
	{
		return *_font;
	}

	[[nodiscard]] rhi::Device& Application::device() noexcept
	{
		return *_device;
	}

	[[nodiscard]] rhi::CommandList& Application::commandList() noexcept
	{
		return *_commandList;
	}

	[[nodiscard]] rhi::SwapChain& Application::swapChain() noexcept
	{
		return *_swapChain;
	}

	rhi::Format Application::depthFormat() const noexcept
	{
		return rhi::Format::D32Float;
	}

	bool Application::createDepthBuffer()
	{
		// Null the first time: ignored. Otherwise released once the GPU is done with it.
		_device->destroy(_depthBuffer);

		rhi::TextureDesc desc;
		desc.usage = rhi::TextureUsage::DepthTarget;
		desc.format = depthFormat();
		desc.width = _swapChain->width();
		desc.height = _swapChain->height();
		desc.name = "Depth buffer";
		_depthBuffer = _device->createTexture(desc);
		return !_depthBuffer.isNull();
	}

	void Application::runFrame()
	{
		// When the frame began, for the frame limiter at the end.
		const auto frameStart = std::chrono::steady_clock::now();

		// 1. Events: what happened since the last frame.
		_input.beginFrame();
		for (const platform::Event& event : platform::pumpEvents()) {
			// The widgets first: a click on a button does not turn the camera.
			if (_interface.handle(event))
				continue;
			_input.apply(event);
			// The images follow the window, before the game hears of it. The GPU must no longer
			// use them (ADR-0016, section 6). resize() ignores 0 x 0 (minimized).
			if (const auto* resized = std::get_if<platform::WindowResized>(&event)) {
				_device->waitIdle();
				_swapChain->resize(resized->width, resized->height);
				// After the swap chain: it takes its new size. If it fails, the next resize tries again.
				if (!createDepthBuffer())
					LATTICE_LOG_ERROR(Renderer, "Application: no depth buffer, nothing is drawn until the window is resized");
			}
			onEvent(event);
			if (std::holds_alternative<platform::WindowClosed>(event) && onCloseRequested())
				requestQuit();
		}

		// After the events: one of them may have changed the size of the window.
		_ui.begin({ static_cast<float>(_swapChain->width()), static_cast<float>(_swapChain->height()) });

		// 2. Time: this frame's duration, clamped. After a breakpoint or a drag of the window, the
		//    game does not jump a whole second ahead. elapsed is the game's time: the clamped sum.
		const double deltaTime = std::min(_clock.tick(), _desc.maxFrameTime);
		_time.deltaTime = static_cast<float>(deltaTime);
		_time.elapsed += deltaTime;
		++_time.frameCount;

		onUpdate(_time.deltaTime);

		// 3. Fixed steps: as many as fit in the time waiting, at most maxFixedStepsPerFrame.
		const int steps = _stepper.advance(deltaTime);
		_time.fixedAlpha = static_cast<float>(_stepper.alpha());

		// Beyond the cap, the time left is dropped: the game slows down instead of freezing.
		// Say so, but once per second at most, or a slow machine floods the log.
		if (_isSceneRunning && _stepper.droppedTime() > 0.0 && _time.elapsed >= _nextDropWarning) {
			LATTICE_LOG_WARN(Core, "Frame too long: {:.3f} s of game time dropped", _stepper.droppedTime());
			_nextDropWarning = _time.elapsed + 1.0;
		}

		if (_isSceneRunning) {
			// The scene only lists what moved in its last update: the renderer reads it each time.
			for (int step = 0; step < steps; ++step) {
				_scene.fixedUpdate(_time.fixedDeltaTime);
				_renderer->updateBoxes(_scene);
			}

			// 4. Update, once per frame.
			_scene.update(_time.deltaTime);
		}
		else {
			// Only what was changed from outside. Everything is drawn where it is, not between two steps.
			_time.fixedAlpha = 1.0f;
			_scene.updateTransforms();
			_scene.flushDestroyed();
		}
		_renderer->updateBoxes(_scene);

		// 5. Render. Not while minimized: nothing to see, but the game keeps running.
		//    Nor without a depth buffer, after a resize that failed.
		if (!_window->isMinimized() && !_depthBuffer.isNull())
			renderFrame();

		// 6. The models that nothing shows any more. After the updates: one that was destroyed then asked for
		//    again in this frame stays.
		_assets->collectUnused();

		// 7. Frame limiter: sleep the rest of the frame, so that an empty window does not use a
		//    whole core. Coarse (Windows' sleep is about 1 ms): the swap chain's vsync will pace
		//    the loop properly later.
		if (_desc.targetFrameRate > 0) {
			const std::chrono::duration<double> frameDuration(1.0 / _desc.targetFrameRate);
			std::this_thread::sleep_until(frameStart
				+ std::chrono::duration_cast<std::chrono::steady_clock::duration>(frameDuration));
		}
	}

	void Application::onRenderScene(const renderer::RenderTargets& window)
	{
		_renderer->render(*_commandList, window, _time.fixedAlpha, _time.deltaTime);
	}

	void Application::renderFrame()
	{
		// Waits for the GPU to finish the frame that used this slot, two frames ago.
		_device->beginFrame();

		// Their size is read every frame: it follows the window when it is resized.
		const rhi::TextureHandle backBuffer = _swapChain->currentBackBuffer();
		const std::uint32_t width = _swapChain->width();
		const std::uint32_t height = _swapChain->height();

		// The back buffer goes from the screen to drawing. The depth buffer stays in the DepthWrite
		// state: no barrier.
		_commandList->begin();
		_commandList->barrier(backBuffer, rhi::ResourceState::Present, rhi::ResourceState::RenderTarget);

		// The scene, or the background alone without a camera. Clears both.
		onRenderScene({ backBuffer, _depthBuffer, width, height, _desc.clearColor });

		// The game draws on top, into the whole back buffer, with the depth of the scene.
		_commandList->setRenderTarget(backBuffer, _depthBuffer);
		_commandList->setViewport({ 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height) });
		_commandList->setScissor({ 0, 0, width, height });
		onRender(_time.fixedAlpha);

		// The interface, over everything. Placed now: the updates and onRender may have changed a text.
		_interface.arrange({ static_cast<float>(width), static_cast<float>(height) });
		_interface.draw({ _ui, _glyphs });
		_window->setCursor(_interface.cursor());
		_painter->draw(*_commandList, backBuffer, width, height, _ui, _glyphs);

		// Back to the screen, then sent to the GPU and shown at the next refresh.
		_commandList->barrier(backBuffer, rhi::ResourceState::RenderTarget, rhi::ResourceState::Present);
		_commandList->end();
		_device->submit(*_commandList);
		_swapChain->present();
		_device->endFrame();
	}
}
