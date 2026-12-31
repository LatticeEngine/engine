#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "Math/Vector.h"
#include "Platform/Platform.h"
#include "Platform/Window.h"
#include "RHI/CommandList.h"
#include "RHI/Pipeline.h"
#include "RHI/Shader.h"
#include "RHI/SwapChain.h"
#include "Vulkan/Device.h"

// ADR-0027, section 7: a window drawn with Vulkan, but only through the classes of the RHI, as the engine does.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::platform::Window;
	using lattice::platform::WindowDesc;
	using lattice::rhi::QueueType;
	using lattice::rhi::ResourceState;
	using lattice::rhi::TextureHandle;
	using lattice::vulkan::Functions;

	constexpr lattice::math::Vec4 kBlue{ 0.1f, 0.2f, 0.4f, 1.0f };

	// Keeps the warnings and the errors of the Renderer: in Debug, those of the validation layer too.
	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& messages) : _messages(messages) {}
		void write(Level level, Category category, std::string_view message, std::string_view) override
		{
			if (category == Category::Renderer && level >= Level::Warn)
				_messages.emplace_back(message);
		}
	private:
		std::vector<std::string>& _messages;
	};

	class VulkanWindow : public testing::Test {
	protected:
		static constexpr std::uint32_t kWidth = 320;
		static constexpr std::uint32_t kHeight = 200;

		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
			device = lattice::vulkan::Device::create();
			ASSERT_NE(device, nullptr);
			open(kWidth, kHeight, false);
		}

		void TearDown() override
		{
			if (device != nullptr)
				device->waitIdle();	// the GPU can still read the list
			Logger::getInstance().clearSinks();
		}

		void open(std::uint32_t width, std::uint32_t height, bool visible)
		{
			list.reset();
			swapChain.reset();
			WindowDesc desc;
			desc.title = "Lattice - Vulkan";
			desc.width = width;
			desc.height = height;
			desc.visible = visible;
			window = Window::create(desc);
			ASSERT_NE(window, nullptr);
			swapChain = device->createSwapChain(*window);
			ASSERT_NE(swapChain, nullptr) << (messages.empty() ? "" : messages.front());
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);
		}

		HWND hwnd() const { return static_cast<HWND>(window->nativeHandle().hwnd); }

		// Changes the size of the window itself, without telling the swap chain.
		void changeWindow(int width, int height)
		{
			RECT rect{ 0, 0, width, height };
			AdjustWindowRectExForDpi(&rect, static_cast<DWORD>(GetWindowLongPtrW(hwnd(), GWL_STYLE)), FALSE,
				static_cast<DWORD>(GetWindowLongPtrW(hwnd(), GWL_EXSTYLE)), GetDpiForWindow(hwnd()));
			SetWindowPos(hwnd(), nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
		}

		// One whole frame, as the engine makes it.
		void drawFrame()
		{
			device->beginFrame();
			const TextureHandle image = swapChain->currentBackBuffer();
			list->begin();
			list->barrier(image, ResourceState::Present, ResourceState::RenderTarget);
			list->clearRenderTarget(image, kBlue);
			if (!pipeline.isNull()) {
				list->setRenderTarget(image);
				list->setViewport({ 0.0f, 0.0f, static_cast<float>(swapChain->width()), static_cast<float>(swapChain->height()) });
				list->setScissor({ 0, 0, swapChain->width(), swapChain->height() });
				list->setPipeline(pipeline);
				list->draw(3);
			}
			list->barrier(image, ResourceState::RenderTarget, ResourceState::Present);
			list->end();
			device->submit(*list);
			swapChain->present();
			device->endFrame();
		}

		// drawFrame() then draws the triangle of tests/Shaders/Triangle.vs.hlsl.
		void createTriangle()
		{
			using lattice::rhi::ShaderStage;
			const auto vertexShader = lattice::rhi::loadShader(lattice::rhi::Backend::Vulkan, "Triangle", ShaderStage::Vertex);
			const auto pixelShader = lattice::rhi::loadShader(lattice::rhi::Backend::Vulkan, "Triangle", ShaderStage::Pixel);
			ASSERT_TRUE(vertexShader && pixelShader);
			lattice::rhi::PipelineDesc desc;
			desc.vertexShader = &*vertexShader;
			desc.pixelShader = &*pixelShader;
			desc.renderTargetFormat = swapChain->format();
			desc.name = "Triangle";
			pipeline = device->createPipeline(desc);
			ASSERT_FALSE(pipeline.isNull());
		}

		// Destroys everything: the validation layer complains if something is still there.
		void destroyAll()
		{
			device->waitIdle();
			list.reset();
			swapChain.reset();
			device.reset();
		}

		// The table is const only for its users: the instance of the test is not.
		Functions& functions() { return const_cast<Functions&>(static_cast<lattice::vulkan::Device&>(*device).instance().functions()); }

		// The members are destroyed from the last one: the swap chain goes before the window and the device.
		std::vector<std::string> messages;
		std::unique_ptr<lattice::rhi::Device> device;
		std::unique_ptr<Window> window;
		std::unique_ptr<lattice::rhi::SwapChain> swapChain;
		std::unique_ptr<lattice::rhi::CommandList> list;
		lattice::rhi::PipelineHandle pipeline;	// null: only the clear
	};

	PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR realCapabilities = nullptr;

	VKAPI_ATTR VkResult VKAPI_CALL minimisedWindow(VkPhysicalDevice card, VkSurfaceKHR surface, VkSurfaceCapabilitiesKHR* capabilities)
	{
		const VkResult result = realCapabilities(card, surface, capabilities);
		capabilities->currentExtent = { 0, 0 };
		return result;
	}

	// Shows the image, then says that the window changed: a real card does it, but lavapipe never does.
	PFN_vkQueuePresentKHR realPresent = nullptr;

	VKAPI_ATTR VkResult VKAPI_CALL windowChanged(VkQueue queue, const VkPresentInfoKHR* info)
	{
		const VkResult result = realPresent(queue, info);
		return result < 0 ? result : VK_ERROR_OUT_OF_DATE_KHR;
	}

	VKAPI_ATTR VkResult VKAPI_CALL deviceLost(VkQueue, const VkPresentInfoKHR*)
	{
		return VK_ERROR_DEVICE_LOST;
	}
}

TEST_F(VulkanWindow, ShowsManyFramesWithoutAValidationMessage)
{
	EXPECT_EQ(swapChain->width(), kWidth);
	EXPECT_EQ(swapChain->height(), kHeight);
	EXPECT_NE(swapChain->format(), lattice::rhi::Format::Unknown);

	// Enough for each image and each frame in flight to come back several times.
	for (int frame = 0; frame < 20; ++frame) {
		ASSERT_FALSE(swapChain->currentBackBuffer().isNull()) << frame;
		drawFrame();
	}

	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanWindow, ShowsATriangleFrameAfterFrameAndAfterAResize)
{
	createTriangle();
	for (int frame = 0; frame < 10; ++frame)
		drawFrame();
	device->waitIdle();
	changeWindow(400, 300);
	swapChain->resize(window->width(), window->height());
	for (int frame = 0; frame < 6; ++frame)
		drawFrame();
	device->destroy(pipeline);	// the frames in flight still draw with it
	pipeline = {};
	for (int frame = 0; frame < 4; ++frame)
		drawFrame();
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanWindow, IsDestroyedRightAfterItsCreation)
{
	// An image was taken, and nobody drew into it.
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanWindow, CanPresentWithoutDrawing)
{
	for (int frame = 0; frame < 6; ++frame) {
		device->beginFrame();
		swapChain->present();
		device->endFrame();
	}
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanWindow, FollowsTheSizeOfTheWindow)
{
	drawFrame();
	const TextureHandle old = swapChain->currentBackBuffer();

	for (const int size : { 400, 240, 500 }) {
		SCOPED_TRACE(size);
		changeWindow(size, size - 40);
		device->waitIdle();
		swapChain->resize(window->width(), window->height());
		EXPECT_EQ(swapChain->width(), window->width());
		EXPECT_EQ(swapChain->height(), window->height());
		for (int frame = 0; frame < 4; ++frame)
			drawFrame();
	}
	EXPECT_NE(swapChain->width(), kWidth);
	EXPECT_TRUE(messages.empty()) << messages.front();

	// The handles of the old images are dead: they are refused, not used.
	device->waitIdle();
	list->begin();
	list->clearRenderTarget(old, kBlue);
	list->end();
	EXPECT_EQ(messages.size(), 1u);
	messages.clear();

	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanWindow, MakesItsImagesAgainWhenNobodyToldItTheNewSize)
{
	drawFrame();
	changeWindow(400, 300);
	realPresent = functions().vkQueuePresentKHR;
	functions().vkQueuePresentKHR = windowChanged;
	drawFrame();
	functions().vkQueuePresentKHR = realPresent;
	for (int frame = 0; frame < 6; ++frame)
		drawFrame();
	EXPECT_EQ(swapChain->width(), window->width());
	EXPECT_EQ(swapChain->height(), window->height());
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanWindow, HasNoImageWhileMinimisedThenComesBack)
{
	drawFrame();
	realCapabilities = functions().vkGetPhysicalDeviceSurfaceCapabilitiesKHR;
	functions().vkGetPhysicalDeviceSurfaceCapabilitiesKHR = minimisedWindow;
	swapChain->resize(kWidth + 1, kHeight);
	EXPECT_TRUE(swapChain->currentBackBuffer().isNull());
	swapChain->present();
	EXPECT_TRUE(swapChain->currentBackBuffer().isNull());
	EXPECT_EQ(swapChain->width(), kWidth);	// the last one it had

	functions().vkGetPhysicalDeviceSurfaceCapabilitiesKHR = realCapabilities;
	swapChain->present();
	EXPECT_FALSE(swapChain->currentBackBuffer().isNull());
	drawFrame();
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();	// this is normal, not an error
}

TEST_F(VulkanWindow, IgnoresAResizeToNothingOrToTheSameSize)
{
	const TextureHandle image = swapChain->currentBackBuffer();
	swapChain->resize(0, 0);
	swapChain->resize(kWidth, kHeight);
	EXPECT_EQ(swapChain->currentBackBuffer(), image);
}

TEST_F(VulkanWindow, AFailureToShowIsLogged)
{
	const PFN_vkQueuePresentKHR real = functions().vkQueuePresentKHR;
	functions().vkQueuePresentKHR = deviceLost;
	drawFrame();
	EXPECT_EQ(messages.size(), 1u);
	EXPECT_TRUE(swapChain->currentBackBuffer().isNull());
	functions().vkQueuePresentKHR = real;
}

TEST_F(VulkanWindow, WrongCommandsAreLoggedAndSkipped)
{
	const std::unique_ptr<lattice::rhi::CommandList> compute = device->createCommandList(QueueType::Compute);
	ASSERT_NE(compute, nullptr);
	const TextureHandle image = swapChain->currentBackBuffer();

	list->begin();
	list->barrier(TextureHandle{}, ResourceState::Present, ResourceState::RenderTarget);
	EXPECT_EQ(messages.size(), 1u);
	list->clearRenderTarget(TextureHandle{}, kBlue);
	EXPECT_EQ(messages.size(), 2u);
	list->barrier(image, ResourceState::Present, ResourceState::ShaderRead);	// it is not made for that
	EXPECT_EQ(messages.size(), 3u);
	list->end();

	compute->begin();
	compute->clearRenderTarget(image, kBlue);
	EXPECT_EQ(messages.size(), 4u);
	compute->barrier(image, ResourceState::Present, ResourceState::RenderTarget);
	EXPECT_EQ(messages.size(), 5u);
	compute->end();
}

// The triangle, to be looked at for 8 seconds. Disabled: it needs a real screen.
TEST_F(VulkanWindow, DISABLED_ATriangleOnTheScreen)
{
	open(1280, 720, true);
	createTriangle();
	SetWindowPos(hwnd(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
	const auto start = std::chrono::steady_clock::now();
	while (std::chrono::steady_clock::now() < start + std::chrono::seconds(8)) {
		(void)lattice::platform::pumpEvents();
		drawFrame();
	}

	// Near the top of the triangle, which is red.
	POINT point{ 640, 190 };
	ClientToScreen(hwnd(), &point);
	const HDC desktop = GetDC(nullptr);
	const COLORREF pixel = GetPixel(desktop, point.x, point.y);
	ReleaseDC(nullptr, desktop);
	EXPECT_GT(GetRValue(pixel), 230);
	EXPECT_LT(GetGValue(pixel), 90);
	EXPECT_TRUE(messages.empty()) << messages.front();
}

// Opens a window on the screen for some seconds, changes its size, then reads the color of a pixel there. Disabled: it
// needs a real screen.
// lattice_vulkanrhi_tests --gtest_also_run_disabled_tests --gtest_filter=VulkanWindow.*OnTheScreen
TEST_F(VulkanWindow, DISABLED_AColourOnTheScreen)
{
	open(640, 360, true);
	SetWindowPos(hwnd(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
	const auto start = std::chrono::steady_clock::now();
	bool changed = false;
	while (std::chrono::steady_clock::now() < start + std::chrono::seconds(4)) {
		(void)lattice::platform::pumpEvents();
		if (!changed && std::chrono::steady_clock::now() > start + std::chrono::seconds(2)) {
			changed = true;
			changeWindow(800, 500);
			device->waitIdle();
			swapChain->resize(window->width(), window->height());
		}
		drawFrame();
	}

	// Near the corner that only the new size has.
	POINT point{ 780, 480 };
	ClientToScreen(hwnd(), &point);
	const HDC desktop = GetDC(nullptr);
	const COLORREF pixel = GetPixel(desktop, point.x, point.y);
	ReleaseDC(nullptr, desktop);
	// 0.1, 0.2 and 0.4 are linear: the screen gets them in sRGB.
	EXPECT_NEAR(GetRValue(pixel), 89, 2);
	EXPECT_NEAR(GetGValue(pixel), 124, 2);
	EXPECT_NEAR(GetBValue(pixel), 170, 2);
	EXPECT_TRUE(messages.empty()) << messages.front();
}
