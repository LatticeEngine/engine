#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <system_error>
#include <type_traits>
#include <variant>
#include <vector>

#include "D3D12/Device.h"
#include "Engine/Application.h"
#include "Logging/Logger.h"
#include "Logging/Sink/ConsoleSink.h"
#include "Platform/Event.h"
#include "Platform/Key.h"
#include "Platform/Platform.h"
#include "Platform/Window.h"
#include "Scene/Component.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Time/Time.h"

// The test posts WM_CLOSE to the window: only the test includes <windows.h>, never the engine.
// (The D3D12 tests in the same executable already get both macros from D3D12RHI.)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// ADR-0013, section 7 and 8, and the amendment for step 4: lattice::engine::Application.
// Every application here has a hidden window (WindowDesc::visible = false) and quits by itself
// after a given number of frames, counted in onRender (a hidden window is not minimized, so
// onRender runs every frame). Running frames needs an adapter that runs Direct3D 12; a CI runner
// has one, the Microsoft Basic Render Driver (CPU rendering). On a machine with none at all, the
// tests that call run() are skipped.

namespace {
	using lattice::core::Time;
	using lattice::engine::Application;
	using lattice::engine::ApplicationDesc;
	using lattice::platform::Event;
	using lattice::platform::Key;
	using lattice::platform::WindowClosed;
	using lattice::platform::WindowDesc;
	using lattice::scene::Component;

	// Whether this machine can create a Direct3D 12 device, asked once. Without one, Application
	// gets no device and run() returns 1 at once: the tests that run frames skip.
	bool hasGpu()
	{
		static const bool has = lattice::d3d12::Device::create() != nullptr;
		return has;
	}

	ApplicationDesc hidden()
	{
		ApplicationDesc desc;
		desc.window.title = "Lattice test";
		desc.window.width = 320;
		desc.window.height = 240;
		desc.window.visible = false;
		return desc;
	}

	// Records what the application calls, and quits after quitAfter frames (0: from onStartup).
	class TestApp : public Application {
	public:
		TestApp(const ApplicationDesc& desc, int quitAfter) : Application(desc), _quitAfter(quitAfter) {}

		std::vector<std::string> calls;		// "startup", "shutdown"
		std::vector<float> alphas;			// one per onRender
		std::vector<Event> events;			// every onEvent
		std::function<void(TestApp&)> atStartup;	// runs in onStartup, before a quit from there

		[[nodiscard]] int renders() const { return static_cast<int>(alphas.size()); }

	protected:
		void onStartup() override
		{
			calls.emplace_back("startup");
			if (atStartup)
				atStartup(*this);
			if (_quitAfter == 0)
				requestQuit();
		}

		void onShutdown() override { calls.emplace_back("shutdown"); }

		void onEvent(const Event& event) override { events.push_back(event); }

		void onRender(float alpha) override
		{
			alphas.push_back(alpha);
			if (renders() >= _quitAfter)
				requestQuit();
		}

	private:
		int _quitAfter;
	};

	// Counts the scene's update and fixedUpdate calls, and keeps the last step it was given.
	class Counter : public Component {
	public:
		int updates = 0;
		int fixedUpdates = 0;
		float lastFixedDeltaTime = 0.0f;

		void update(float /*deltaTime*/) override { ++updates; }
		void fixedUpdate(float fixedDeltaTime) override
		{
			++fixedUpdates;
			lastFixedDeltaTime = fixedDeltaTime;
		}
	};
}

// =============================================================================================
// ApplicationDesc
// =============================================================================================

TEST(EngineApplicationDesc, Defaults)
{
	const ApplicationDesc desc;
	EXPECT_EQ(desc.window.title, WindowDesc{}.title);
	EXPECT_EQ(desc.window.width, WindowDesc{}.width);
	EXPECT_EQ(desc.window.height, WindowDesc{}.height);
	EXPECT_DOUBLE_EQ(desc.fixedTimeStep, 1.0 / 50.0);
	EXPECT_EQ(desc.maxFixedStepsPerFrame, 5);
	EXPECT_DOUBLE_EQ(desc.maxFrameTime, 0.25);
	EXPECT_EQ(desc.targetFrameRate, 0);
	EXPECT_TRUE(desc.logName.empty());	// no file unless a program asks for one
}

// =============================================================================================
// The log file (ADR-0029, section 11)
// =============================================================================================

namespace {
	namespace fs = std::filesystem;

	// The logs of the tests are in log/ next to lattice_engine_tests.exe: found by their name, and removed at the end.
	class ApplicationLog : public ::testing::Test {
	protected:
		static constexpr const char* kName = "lattice_log_test";

		void SetUp() override { removeLogs(); }

		void TearDown() override
		{
			// Closes the file, which can then be removed.
			lattice::Logger::getInstance().clearSinks();
			lattice::Logger::getInstance().addSink(std::make_unique<lattice::logging::ConsoleSink>());
			removeLogs();
		}

		static std::vector<fs::path> logs()
		{
			std::vector<fs::path> found;
			std::error_code ignored;	// the folder may not exist
			for (const fs::directory_entry& entry : fs::directory_iterator(lattice::platform::executableDirectory() / "log", ignored))
				if (entry.path().filename().wstring().starts_with(L"lattice_log_test_"))
					found.push_back(entry.path());
			return found;
		}

		static void removeLogs()
		{
			std::error_code ignored;
			for (const fs::path& path : logs())
				fs::remove(path, ignored);
		}

		static std::string read(const fs::path& path)
		{
			std::ifstream file(path);
			return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
		}
	};
}

TEST_F(ApplicationLog, IsInAFolderNextToTheExecutableAndSaysWhereItIs)
{
	ApplicationDesc desc = hidden();
	desc.logName = kName;
	const Application app(desc);

	ASSERT_EQ(logs().size(), 1u);
	lattice::Logger::getInstance().clearSinks();	// writes what waits in memory
	EXPECT_NE(read(logs()[0]).find(logs()[0].filename().string()), std::string::npos);
}

TEST_F(ApplicationLog, HoldsWhatTheDeviceSays)
{
	if (!hasGpu())
		GTEST_SKIP() << "no Direct3D 12 device on this machine";
	ApplicationDesc desc = hidden();
	desc.logName = kName;
	const Application app(desc);

	ASSERT_EQ(logs().size(), 1u);
	lattice::Logger::getInstance().clearSinks();
	EXPECT_NE(read(logs()[0]).find("GPU: "), std::string::npos);
}

TEST_F(ApplicationLog, IsNotWrittenWithoutAName)
{
	const Application app(hidden());
	EXPECT_TRUE(logs().empty());
}

// =============================================================================================
// Construction
// =============================================================================================

TEST(EngineApplication, IsNeitherCopyableNorMovable)
{
	// It owns the window, and the window gave its address to Windows.
	EXPECT_FALSE(std::is_copy_constructible_v<Application>);
	EXPECT_FALSE(std::is_copy_assignable_v<Application>);
	EXPECT_FALSE(std::is_move_constructible_v<Application>);
	EXPECT_FALSE(std::is_move_assignable_v<Application>);
}

TEST(EngineApplication, CreatesTheWindowItWasAskedFor)
{
	TestApp app(hidden(), 1);
	EXPECT_EQ(app.window().width(), 320u);
	EXPECT_EQ(app.window().height(), 240u);
}

TEST(EngineApplication, TimeBeforeTheFirstFrame)
{
	ApplicationDesc desc = hidden();
	desc.fixedTimeStep = 1.0 / 60.0;
	const TestApp app(desc, 1);

	const Time& time = app.time();
	EXPECT_EQ(time.frameCount, 0u);
	EXPECT_EQ(time.deltaTime, 0.0f);
	EXPECT_EQ(time.elapsed, 0.0);
	EXPECT_EQ(time.fixedAlpha, 0.0f);
	EXPECT_FLOAT_EQ(time.fixedDeltaTime, static_cast<float>(1.0 / 60.0));
}

TEST(EngineApplication, NoKeyIsDownBeforeTheFirstFrame)
{
	const TestApp app(hidden(), 1);
	EXPECT_FALSE(app.input().isKeyDown(Key::Space));
}

// =============================================================================================
// run
// =============================================================================================

TEST(EngineApplicationRun, ReturnsZero)
{
	if (!hasGpu())
		GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
	TestApp app(hidden(), 3);
	EXPECT_EQ(app.run(), 0);
}

TEST(EngineApplicationRun, StartsUpAndShutsDownOnceInOrder)
{
	if (!hasGpu())
		GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
	TestApp app(hidden(), 3);
	(void)app.run();
	EXPECT_EQ(app.calls, (std::vector<std::string>{ "startup", "shutdown" }));
}

TEST(EngineApplicationRun, RunsUntilAQuitIsRequested)
{
	if (!hasGpu())
		GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
	// requestQuit() in the 5th onRender: that frame ends, no 6th one.
	TestApp app(hidden(), 5);
	(void)app.run();
	EXPECT_EQ(app.renders(), 5);
	EXPECT_EQ(app.time().frameCount, 5u);
}

TEST(EngineApplicationRun, AQuitFromStartupRunsNoFrame)
{
	if (!hasGpu())
		GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
	TestApp app(hidden(), 0);
	EXPECT_EQ(app.run(), 0);
	EXPECT_EQ(app.renders(), 0);
	EXPECT_EQ(app.time().frameCount, 0u);
	EXPECT_EQ(app.calls, (std::vector<std::string>{ "startup", "shutdown" }));
}

TEST(EngineApplicationRun, TheSceneExistsAtStartup)
{
	if (!hasGpu())
		GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
	TestApp app(hidden(), 1);
	std::size_t before = 0;
	app.atStartup = [&before](TestApp& self) {
		before = self.scene().nodeCount();
		(void)self.scene().createNode("level");
	};
	(void)app.run();
	EXPECT_GE(before, 1u);	// the root
	EXPECT_EQ(app.scene().nodeCount(), before + 1);
}

// =============================================================================================
// Time
// =============================================================================================

TEST(EngineApplicationTime, AfterSomeFrames)
{
	if (!hasGpu())
		GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
	TestApp app(hidden(), 4);
	(void)app.run();

	const Time& time = app.time();
	EXPECT_EQ(time.frameCount, 4u);
	EXPECT_GE(time.deltaTime, 0.0f);
	EXPECT_LE(time.deltaTime, 0.25f);
	EXPECT_GE(time.elapsed, static_cast<double>(time.deltaTime));
	EXPECT_GE(time.fixedAlpha, 0.0f);
	EXPECT_LT(time.fixedAlpha, 1.0f);
}

TEST(EngineApplicationTime, OnRenderGetsTheAlphaOfTheFrame)
{
	if (!hasGpu())
		GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
	TestApp app(hidden(), 4);
	(void)app.run();

	ASSERT_EQ(app.alphas.size(), 4u);
	for (const float alpha : app.alphas) {
		EXPECT_GE(alpha, 0.0f);
		EXPECT_LT(alpha, 1.0f);
	}
	EXPECT_EQ(app.alphas.back(), app.time().fixedAlpha);
}

TEST(EngineApplicationTime, DeltaTimeIsClampedAndElapsedSumsTheClampedDeltas)
{
	if (!hasGpu())
		GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
	// Frames of 10 ms at least (the limiter), clamped to 1 ms: the game's time moves 1 ms per frame.
	// The first frame starts when the clock is reset, after onStartup: it may be shorter.
	ApplicationDesc desc = hidden();
	desc.targetFrameRate = 100;
	desc.maxFrameTime = 0.001;
	TestApp app(desc, 5);
	(void)app.run();

	EXPECT_FLOAT_EQ(app.time().deltaTime, 0.001f);
	EXPECT_GE(app.time().elapsed, 4 * 0.001 - 1e-9);
	EXPECT_LE(app.time().elapsed, 5 * 0.001 + 1e-9);
}

// =============================================================================================
// The scene's updates
// =============================================================================================

TEST(EngineApplicationScene, UpdatesTheSceneOncePerFrame)
{
	if (!hasGpu())
		GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
	TestApp app(hidden(), 6);
	Counter* counter = nullptr;
	app.atStartup = [&counter](TestApp& self) {
		counter = &self.scene().createNode("counter").addComponent<Counter>();
	};
	(void)app.run();

	ASSERT_NE(counter, nullptr);
	EXPECT_EQ(counter->updates, 6);
}

TEST(EngineApplicationScene, FixedStepsFollowTheTimeAndAreCapped)
{
	if (!hasGpu())
		GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
	// Steps of 1 ms, frames of 10 ms at least (the limiter): 10 steps would fit in a frame, the
	// cap allows 5. The first frame may be shorter (it starts after onStartup): 0 to 5 steps.
	ApplicationDesc desc = hidden();
	desc.fixedTimeStep = 0.001;
	desc.maxFixedStepsPerFrame = 5;
	desc.targetFrameRate = 100;
	constexpr int frames = 4;
	TestApp app(desc, frames);
	Counter* counter = nullptr;
	app.atStartup = [&counter](TestApp& self) {
		counter = &self.scene().createNode("counter").addComponent<Counter>();
	};
	(void)app.run();

	ASSERT_NE(counter, nullptr);
	EXPECT_GE(counter->fixedUpdates, 5 * (frames - 1));
	EXPECT_LE(counter->fixedUpdates, 5 * frames);
	EXPECT_FLOAT_EQ(counter->lastFixedDeltaTime, 0.001f);
	EXPECT_FLOAT_EQ(app.time().fixedDeltaTime, 0.001f);
}

// =============================================================================================
// Frame limiter
// =============================================================================================

TEST(EngineApplicationLimiter, SlowsTheLoopDown)
{
	if (!hasGpu())
		GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
	// 50 frames per second: 6 frames take 100 ms at least (120 ms, minus the first one's sleep).
	ApplicationDesc desc = hidden();
	desc.targetFrameRate = 50;
	TestApp app(desc, 6);

	const auto start = std::chrono::steady_clock::now();
	(void)app.run();
	const auto duration = std::chrono::steady_clock::now() - start;

	EXPECT_GE(duration, std::chrono::milliseconds(100));
}

// =============================================================================================
// Events
// =============================================================================================

TEST(EngineApplicationEvents, ClosingTheWindowQuits)
{
	if (!hasGpu())
		GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
	// The close button or Alt+F4: Windows posts WM_CLOSE. The frame that reads it is the last.
	TestApp app(hidden(), 1000);
	app.atStartup = [](TestApp& self) {
		const auto hwnd = static_cast<HWND>(self.window().nativeHandle().hwnd);
		PostMessageW(hwnd, WM_CLOSE, 0, 0);
	};
	EXPECT_EQ(app.run(), 0);
	EXPECT_EQ(app.renders(), 1);
}

TEST(EngineApplicationEvents, OnEventReceivesTheEvents)
{
	if (!hasGpu())
		GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
	TestApp app(hidden(), 1000);
	app.atStartup = [](TestApp& self) {
		const auto hwnd = static_cast<HWND>(self.window().nativeHandle().hwnd);
		PostMessageW(hwnd, WM_CLOSE, 0, 0);
	};
	(void)app.run();

	bool closed = false;
	for (const Event& event : app.events)
		closed = closed || std::holds_alternative<WindowClosed>(event);
	EXPECT_TRUE(closed);
}
