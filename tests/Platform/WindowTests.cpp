#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <variant>

#include "Platform/Platform.h"
#include "Platform/Window.h"

// ADR-0013, section 3 and the amendment for step 3: the smoke test of the Win32 window.
// The windows are hidden (WindowDesc::visible = false): running the tests flashes nothing.
// What needs a user (typing, focus, resizing, DPI changes) is checked by hand in the sandbox.

namespace {
	using namespace lattice::platform;

	WindowDesc hidden(std::uint32_t width = 640, std::uint32_t height = 480)
	{
		WindowDesc desc;
		desc.title = "Lattice test";
		desc.width = width;
		desc.height = height;
		desc.visible = false;
		return desc;
	}
}

// =============================================================================================
// WindowDesc
// =============================================================================================

TEST(PlatformWindowDesc, Defaults)
{
	const WindowDesc desc;
	EXPECT_EQ(desc.title, "Lattice");
	EXPECT_EQ(desc.width, 1280u);
	EXPECT_EQ(desc.height, 720u);
	EXPECT_TRUE(desc.resizable);
	EXPECT_TRUE(desc.visible);
}

TEST(PlatformWindowDesc, NativeHandleStartsNull)
{
	const NativeWindowHandle handle;
	EXPECT_EQ(handle.hwnd, nullptr);
	EXPECT_EQ(handle.hinstance, nullptr);
}

// =============================================================================================
// Window
// =============================================================================================

TEST(PlatformWindow, CreatesAWindow)
{
	const std::unique_ptr<Window> window = Window::create(hidden());
	ASSERT_NE(window, nullptr);
}

TEST(PlatformWindow, TheClientAreaHasTheRequestedSize)
{
	// Physical pixels, client area: the borders and the title bar are not counted.
	const std::unique_ptr<Window> window = Window::create(hidden(640, 480));
	ASSERT_NE(window, nullptr);
	EXPECT_EQ(window->width(), 640u);
	EXPECT_EQ(window->height(), 480u);
}

TEST(PlatformWindow, ANonResizableWindowToo)
{
	WindowDesc desc = hidden(320, 200);
	desc.resizable = false;
	const std::unique_ptr<Window> window = Window::create(desc);
	ASSERT_NE(window, nullptr);
	EXPECT_EQ(window->width(), 320u);
	EXPECT_EQ(window->height(), 200u);
}

TEST(PlatformWindow, TheNativeHandleIsSet)
{
	// What the RHI will build its swap chain from.
	const std::unique_ptr<Window> window = Window::create(hidden());
	ASSERT_NE(window, nullptr);
	const NativeWindowHandle handle = window->nativeHandle();
	EXPECT_NE(handle.hwnd, nullptr);
	EXPECT_NE(handle.hinstance, nullptr);
}

TEST(PlatformWindow, AHiddenWindowIsNotMinimized)
{
	const std::unique_ptr<Window> window = Window::create(hidden());
	ASSERT_NE(window, nullptr);
	EXPECT_FALSE(window->isMinimized());
}

TEST(PlatformWindow, TheDpiScaleIsPositive)
{
	// 1.0 at 100 %, 1.5 at 150 %: it depends on the screen, but it is never 0.
	const std::unique_ptr<Window> window = Window::create(hidden());
	ASSERT_NE(window, nullptr);
	EXPECT_GT(window->dpiScale(), 0.0f);
}

TEST(PlatformWindow, SetTitleAcceptsUtf8)
{
	const std::unique_ptr<Window> window = Window::create(hidden());
	ASSERT_NE(window, nullptr);
	window->setTitle("Lattice - \xC3\xAA \xE2\x82\xAC \xF0\x9F\x8E\xAE");	// e circumflex, euro, a game controller
	window->setTitle("");
	SUCCEED();
}

TEST(PlatformWindow, WindowsCanBeCreatedAgain)
{
	// The window class is registered once, not once per window.
	for (int i = 0; i < 3; ++i) {
		const std::unique_ptr<Window> window = Window::create(hidden());
		ASSERT_NE(window, nullptr) << "window " << i;
	}
}

TEST(PlatformWindow, TwoWindowsAtTheSameTime)
{
	// One window for the engine for now, but nothing should break with two (an editor later).
	const std::unique_ptr<Window> first = Window::create(hidden(640, 480));
	const std::unique_ptr<Window> second = Window::create(hidden(320, 200));
	ASSERT_NE(first, nullptr);
	ASSERT_NE(second, nullptr);
	EXPECT_NE(first->nativeHandle().hwnd, second->nativeHandle().hwnd);
	EXPECT_EQ(first->width(), 640u);
	EXPECT_EQ(second->width(), 320u);
}

// =============================================================================================
// pumpEvents
// =============================================================================================

TEST(PlatformPump, ReturnsWithoutBlocking)
{
	const std::unique_ptr<Window> window = Window::create(hidden());
	ASSERT_NE(window, nullptr);
	const auto start = std::chrono::steady_clock::now();
	for (int i = 0; i < 10; ++i)
		(void)pumpEvents();
	EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(1));	// PeekMessage, not GetMessage
}

TEST(PlatformPump, WorksWithoutAWindow)
{
	(void)pumpEvents();
	SUCCEED();
}

TEST(PlatformPump, WorksAfterTheWindowIsDestroyed)
{
	{
		const std::unique_ptr<Window> window = Window::create(hidden());
		ASSERT_NE(window, nullptr);
		(void)pumpEvents();
	}
	(void)pumpEvents();
	SUCCEED();
}

TEST(PlatformPump, AHiddenWindowSendsNoInput)
{
	// Nothing types or moves the mouse in a hidden window: no input event may appear.
	const std::unique_ptr<Window> window = Window::create(hidden());
	ASSERT_NE(window, nullptr);
	for (int i = 0; i < 5; ++i) {
		for (const Event& event : pumpEvents()) {
			EXPECT_FALSE(std::holds_alternative<KeyPressed>(event));
			EXPECT_FALSE(std::holds_alternative<KeyReleased>(event));
			EXPECT_FALSE(std::holds_alternative<TextInput>(event));
			EXPECT_FALSE(std::holds_alternative<MouseButtonPressed>(event));
			EXPECT_FALSE(std::holds_alternative<MouseWheel>(event));
			EXPECT_FALSE(std::holds_alternative<WindowClosed>(event));
		}
	}
}

// =============================================================================================
// keyName
// =============================================================================================

TEST(PlatformKeyName, UnknownHasNoName)
{
	EXPECT_EQ(keyName(Key::Unknown), "");
}

TEST(PlatformKeyName, KeysHaveANameInTheCurrentLayout)
{
	// The exact names depend on the layout (W is "Z" on AZERTY): only that they exist.
	EXPECT_FALSE(keyName(Key::W).empty());
	EXPECT_FALSE(keyName(Key::Space).empty());
	EXPECT_FALSE(keyName(Key::Escape).empty());
	EXPECT_FALSE(keyName(Key::Up).empty());
	EXPECT_FALSE(keyName(Key::LeftShift).empty());
}
