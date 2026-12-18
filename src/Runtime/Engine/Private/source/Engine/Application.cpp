#include "Engine/Application.h"

#include <algorithm>
#include <chrono>
#include <thread>
#include <variant>

#include "Logging/Logger.h"
#include "Platform/Platform.h"

namespace lattice::engine {
	Application::Application(const ApplicationDesc& desc)
		: _desc(desc)
		, _window(platform::Window::create(desc.window))
		, _stepper(desc.fixedTimeStep, desc.maxFixedStepsPerFrame)
	{
		_time.fixedDeltaTime = static_cast<float>(desc.fixedTimeStep);

		if (!_window)
			LATTICE_LOG_ERROR(Core, "Application: the window could not be created");
	}

	Application::~Application() = default;

	int Application::run() 
	{
		if (!_window)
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

	void Application::runFrame()
	{
		// When the frame began, for the frame limiter at the end.
		const auto frameStart = std::chrono::steady_clock::now();

		// 1. Events: what happened since the last frame.
		_input.beginFrame();
		for (const platform::Event& event : platform::pumpEvents()) {
			_input.apply(event);
			onEvent(event);
			if (std::holds_alternative<platform::WindowClosed>(event))
				requestQuit();
		}

		// 2. Time: this frame's duration, clamped. After a breakpoint or a drag of the window, the
		//    game does not jump a whole second ahead. elapsed is the game's time: the clamped sum.
		const double deltaTime = std::min(_clock.tick(), _desc.maxFrameTime);
		_time.deltaTime = static_cast<float>(deltaTime);
		_time.elapsed += deltaTime;
		++_time.frameCount;

		// 3. Fixed steps: as many as fit in the time waiting, at most maxFixedStepsPerFrame.
		const int steps = _stepper.advance(deltaTime);
		_time.fixedAlpha = static_cast<float>(_stepper.alpha());

		// Beyond the cap, the time left is dropped: the game slows down instead of freezing.
		// Say so, but once per second at most, or a slow machine floods the log.
		if (_stepper.droppedTime() > 0.0 && _time.elapsed >= _nextDropWarning) {
			LATTICE_LOG_WARN(Core, "Frame too long: {:.3f} s of game time dropped", _stepper.droppedTime());
			_nextDropWarning = _time.elapsed + 1.0;
		}

		for (int step = 0; step < steps; ++step)
			_scene.fixedUpdate(_time.fixedDeltaTime);

		// 4. Update, once per frame.
		_scene.update(_time.deltaTime);

		// 5. Render. Not while minimized: nothing to see, but the game keeps running.
		if (!_window->isMinimized())
			onRender(_time.fixedAlpha);

		// 6. Frame limiter: sleep the rest of the frame, so that an empty window does not use a
		//    whole core. Coarse (Windows' sleep is about 1 ms): the swap chain's vsync will pace
		//    the loop properly later.
		if (_desc.targetFrameRate > 0) {
			const std::chrono::duration<double> frameDuration(1.0 / _desc.targetFrameRate);
			std::this_thread::sleep_until(frameStart
				+ std::chrono::duration_cast<std::chrono::steady_clock::duration>(frameDuration));
		}
	}
}
