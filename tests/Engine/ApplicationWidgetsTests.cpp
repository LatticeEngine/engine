#include <gtest/gtest.h>

#include <functional>
#include <map>
#include <variant>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "Engine/Application.h"
#include "Platform/Event.h"
#include "Support/DeviceTest.h"
#include "UI/Button.h"
#include "UI/Pinned.h"

// ADR-0029, section 7: Application places and draws the widgets, and gives them the mouse before the game. The messages of Windows are
// real, the window is hidden.

namespace {
	using lattice::engine::Application;
	using lattice::engine::ApplicationDesc;
	using lattice::platform::MouseButton;
	using lattice::ui::Button;

	// A button in the top left corner. atFrame[n] runs in the frame n, from 1: what it posts arrives in the next one.
	class WidgetsApp : public Application {
	public:
		WidgetsApp(lattice::rhi::Backend backend, int frames) : Application(hidden(backend)), _frames(frames) {}

		std::map<int, std::function<void()>> atFrame;
		Button* button = nullptr;
		int clicks = 0;
		int pressesOfTheGame = 0;
		int releasesOfTheGame = 0;
		int framesHeld = 0;	// by the game, from its input()

		void post(UINT message, WPARAM wParam, int x, int y)
		{
			EXPECT_TRUE(PostMessageW(static_cast<HWND>(window().nativeHandle().hwnd), message, wParam, MAKELPARAM(x, y)));
		}

	protected:
		void onStartup() override
		{
			button = &widgets().addChild<lattice::ui::Pinned>(lattice::ui::Corner::TopLeft, 10.0f).addChild<Button>(font(), "Sun", [this] { ++clicks; });
		}
		void onEvent(const lattice::platform::Event& event) override
		{
			pressesOfTheGame += std::holds_alternative<lattice::platform::MouseButtonPressed>(event) ? 1 : 0;
			releasesOfTheGame += std::holds_alternative<lattice::platform::MouseButtonReleased>(event) ? 1 : 0;
		}
		void onRender(float /*alpha*/) override
		{
			framesHeld += input().isMouseButtonDown(MouseButton::Left) ? 1 : 0;
			++_frame;
			if (const auto found = atFrame.find(_frame); found != atFrame.end())
				found->second();
			if (_frame == _frames)
				requestQuit();
		}

	private:
		static ApplicationDesc hidden(lattice::rhi::Backend backend)
		{
			ApplicationDesc desc;
			desc.backend = backend;
			desc.window.title = "Lattice test";
			desc.window.width = 320;
			desc.window.height = 240;
			desc.window.visible = false;
			return desc;
		}

		int _frames;
		int _frame = 0;
	};

	class EngineApplicationWidgets : public testing::TestWithParam<lattice::rhi::Backend> {
	protected:
		void SetUp() override
		{
			if (!lattice::tests::canRun(GetParam()))
				GTEST_SKIP() << "this machine cannot run the backend";
		}
	};
}

TEST_P(EngineApplicationWidgets, TheyArePlacedAndDrawnEachFrame)
{
	WidgetsApp app(GetParam(), 2);
	ASSERT_EQ(app.run(), 0);
	EXPECT_FLOAT_EQ(app.widgets().rect().width, static_cast<float>(app.swapChain().width()));
	EXPECT_FLOAT_EQ(app.widgets().rect().height, static_cast<float>(app.swapChain().height()));
	EXPECT_FLOAT_EQ(app.button->rect().x, 10.0f);
	EXPECT_FLOAT_EQ(app.button->rect().y, 10.0f);
	EXPECT_EQ(app.ui().vertices().size(), 4u * 4u);	// its rectangle and three letters, once
}

TEST_P(EngineApplicationWidgets, AClickOnAButtonIsNotForTheGame)
{
	WidgetsApp app(GetParam(), 6);
	app.atFrame[1] = [&] { app.post(WM_MOUSEMOVE, 0, 15, 15); app.post(WM_LBUTTONDOWN, MK_LBUTTON, 15, 15); };
	app.atFrame[4] = [&] { app.post(WM_LBUTTONUP, 0, 15, 15); };
	ASSERT_EQ(app.run(), 0);
	EXPECT_EQ(app.clicks, 1);
	EXPECT_EQ(app.pressesOfTheGame, 0);
	EXPECT_EQ(app.releasesOfTheGame, 0);
	EXPECT_EQ(app.framesHeld, 0);
}

TEST_P(EngineApplicationWidgets, AClickOnTheSceneIsForTheGame)
{
	WidgetsApp app(GetParam(), 6);
	app.atFrame[1] = [&] { app.post(WM_MOUSEMOVE, 0, 200, 200); app.post(WM_LBUTTONDOWN, MK_LBUTTON, 200, 200); };
	app.atFrame[4] = [&] { app.post(WM_LBUTTONUP, 0, 200, 200); };
	ASSERT_EQ(app.run(), 0);
	EXPECT_EQ(app.clicks, 0);
	EXPECT_EQ(app.pressesOfTheGame, 1);
	EXPECT_EQ(app.releasesOfTheGame, 1);
	EXPECT_EQ(app.framesHeld, 3);
}

LATTICE_TEST_ON_EACH_BACKEND(EngineApplicationWidgets);
