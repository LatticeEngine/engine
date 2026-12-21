#include <gtest/gtest.h>

#include <cstdint>
#include <memory>

#include "D3D12/Device.h"
#include "Platform/Window.h"
#include "RHI/Device.h"
#include "RHI/SwapChain.h"

// ADR-0016, step 3: the D3D12 swap chain, reached through the RHI interface.
//
//   rhi::Device::createSwapChain(window) -> unique_ptr<rhi::SwapChain> or nullptr
//   rhi::SwapChain: present(), resize(width, height), width(), height()
//
// A present leaves work on the queue: a test that presents calls device->waitIdle() before the
// swap chain is resized or destroyed, as the engine must (ADR-0016, section 6). Without it, the
// debug layer reports OBJECT_DELETED_WHILE_STILL_IN_USE.
//
// The windows are hidden (WindowDesc::visible = false). These tests need a GPU that runs
// Direct3D 12; on a machine without one (CI), they are skipped.

namespace {
	using lattice::platform::Window;
	using lattice::platform::WindowDesc;

	std::unique_ptr<Window> hiddenWindow(std::uint32_t width = 320, std::uint32_t height = 200)
	{
		WindowDesc desc;
		desc.title = "Lattice test";
		desc.width = width;
		desc.height = height;
		desc.visible = false;
		return Window::create(desc);
	}

	// A D3D12 device and a hidden window, or a skipped test when the machine has no D3D12 GPU.
	class D3D12SwapChain : public ::testing::Test {
	protected:
		void SetUp() override
		{
			window = hiddenWindow();
			ASSERT_NE(window, nullptr);
			device = lattice::d3d12::Device::create();
			if (device == nullptr)
				GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
		}

		std::unique_ptr<Window> window;
		std::unique_ptr<lattice::rhi::Device> device;
	};
}

// ---- Creation -----------------------------------------------------------------------------------

TEST_F(D3D12SwapChain, TheDeviceCreatesASwapChainForAWindow)
{
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	EXPECT_NE(swapChain, nullptr);
}

TEST_F(D3D12SwapChain, HasTheSizeOfTheWindow)
{
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	ASSERT_NE(swapChain, nullptr);
	EXPECT_EQ(swapChain->width(), window->width());
	EXPECT_EQ(swapChain->height(), window->height());
}

TEST_F(D3D12SwapChain, FollowsTheSizeOfAnotherWindow)
{
	const std::unique_ptr<Window> other = hiddenWindow(640, 480);
	ASSERT_NE(other, nullptr);
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*other);
	ASSERT_NE(swapChain, nullptr);
	EXPECT_EQ(swapChain->width(), 640u);
	EXPECT_EQ(swapChain->height(), 480u);
}

TEST_F(D3D12SwapChain, CanBeCreatedAgainAfterTheFirstIsDestroyed)
{
	{
		const std::unique_ptr<lattice::rhi::SwapChain> first = device->createSwapChain(*window);
		ASSERT_NE(first, nullptr);
	}
	const std::unique_ptr<lattice::rhi::SwapChain> second = device->createSwapChain(*window);
	EXPECT_NE(second, nullptr);
}

// ---- present ------------------------------------------------------------------------------------

TEST_F(D3D12SwapChain, PresentsSeveralFrames)
{
	// Nothing is drawn yet (that is the clear, next): presenting must still work, frame after frame.
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	ASSERT_NE(swapChain, nullptr);
	for (int frame = 0; frame < 3; ++frame)
		swapChain->present();
	EXPECT_EQ(swapChain->width(), window->width());
	device->waitIdle();
}

// ---- waitIdle -----------------------------------------------------------------------------------

TEST_F(D3D12SwapChain, WaitIdleReturnsWhenNothingWasSent)
{
	device->waitIdle();
	device->waitIdle();
	SUCCEED();
}

TEST_F(D3D12SwapChain, ResizeAfterPresentOnceTheGpuIsIdle)
{
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	ASSERT_NE(swapChain, nullptr);
	swapChain->present();
	device->waitIdle();
	swapChain->resize(500, 400);
	EXPECT_EQ(swapChain->width(), 500u);
	EXPECT_EQ(swapChain->height(), 400u);
	swapChain->present();
	device->waitIdle();
}

// ---- currentBackBuffer --------------------------------------------------------------------------
// The images are textures of the device's pool: d3d12::Device::texture() finds them by handle.

namespace {
	lattice::d3d12::Device& d3d12Device(lattice::rhi::Device& device)
	{
		return static_cast<lattice::d3d12::Device&>(device);
	}
}

TEST_F(D3D12SwapChain, TheCurrentBackBufferIsATextureOfTheDevice)
{
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	ASSERT_NE(swapChain, nullptr);
	const lattice::rhi::TextureHandle backBuffer = swapChain->currentBackBuffer();
	EXPECT_FALSE(backBuffer.isNull());

	const lattice::d3d12::Texture* texture = d3d12Device(*device).texture(backBuffer);
	ASSERT_NE(texture, nullptr);
	EXPECT_NE(texture->resource, nullptr);
	EXPECT_NE(texture->rtv.ptr, 0u);
}

TEST_F(D3D12SwapChain, TheBackBuffersTakeTurnsAfterEachPresent)
{
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	ASSERT_NE(swapChain, nullptr);
	const lattice::rhi::TextureHandle first = swapChain->currentBackBuffer();
	swapChain->present();
	const lattice::rhi::TextureHandle second = swapChain->currentBackBuffer();
	swapChain->present();
	const lattice::rhi::TextureHandle third = swapChain->currentBackBuffer();
	device->waitIdle();

	EXPECT_FALSE(first == second);
	EXPECT_TRUE(first == third);
}

TEST_F(D3D12SwapChain, TheImagesHaveDifferentViews)
{
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	ASSERT_NE(swapChain, nullptr);
	const lattice::d3d12::Texture* first = d3d12Device(*device).texture(swapChain->currentBackBuffer());
	ASSERT_NE(first, nullptr);
	const SIZE_T firstView = first->rtv.ptr;
	swapChain->present();
	const lattice::d3d12::Texture* second = d3d12Device(*device).texture(swapChain->currentBackBuffer());
	ASSERT_NE(second, nullptr);
	EXPECT_NE(second->rtv.ptr, firstView);
	device->waitIdle();
}

TEST_F(D3D12SwapChain, DestroyingTheSwapChainFreesItsImages)
{
	lattice::rhi::TextureHandle backBuffer;
	{
		const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
		ASSERT_NE(swapChain, nullptr);
		backBuffer = swapChain->currentBackBuffer();
		ASSERT_NE(d3d12Device(*device).texture(backBuffer), nullptr);
	}
	EXPECT_EQ(d3d12Device(*device).texture(backBuffer), nullptr);
}

TEST_F(D3D12SwapChain, ResizeReplacesTheImages)
{
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	ASSERT_NE(swapChain, nullptr);
	const lattice::rhi::TextureHandle before = swapChain->currentBackBuffer();
	swapChain->resize(800, 600);

	EXPECT_EQ(d3d12Device(*device).texture(before), nullptr);	// the old handle is stale
	const lattice::d3d12::Texture* after = d3d12Device(*device).texture(swapChain->currentBackBuffer());
	ASSERT_NE(after, nullptr);
	const D3D12_RESOURCE_DESC desc = after->resource->GetDesc();
	EXPECT_EQ(desc.Width, 800u);
	EXPECT_EQ(desc.Height, 600u);
}

TEST_F(D3D12SwapChain, AFailedResizeKeepsTheImages)
{
	// A zero size never reaches ResizeBuffers: the images stay as they are.
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	ASSERT_NE(swapChain, nullptr);
	const lattice::rhi::TextureHandle before = swapChain->currentBackBuffer();
	swapChain->resize(0, 0);
	EXPECT_TRUE(swapChain->currentBackBuffer() == before);
	EXPECT_NE(d3d12Device(*device).texture(before), nullptr);
}

// ---- resize -------------------------------------------------------------------------------------

TEST_F(D3D12SwapChain, ResizeChangesTheSize)
{
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	ASSERT_NE(swapChain, nullptr);
	swapChain->resize(800, 600);
	EXPECT_EQ(swapChain->width(), 800u);
	EXPECT_EQ(swapChain->height(), 600u);
}

TEST_F(D3D12SwapChain, ResizeCanShrink)
{
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	ASSERT_NE(swapChain, nullptr);
	swapChain->resize(64, 32);
	EXPECT_EQ(swapChain->width(), 64u);
	EXPECT_EQ(swapChain->height(), 32u);
}

TEST_F(D3D12SwapChain, ResizeToTheSameSizeKeepsIt)
{
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	ASSERT_NE(swapChain, nullptr);
	swapChain->resize(window->width(), window->height());
	EXPECT_EQ(swapChain->width(), window->width());
	EXPECT_EQ(swapChain->height(), window->height());
}

TEST_F(D3D12SwapChain, AZeroSizeIsIgnored)
{
	// A minimized window has a client area of 0 x 0: the images keep their last size.
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	ASSERT_NE(swapChain, nullptr);
	swapChain->resize(0, 0);
	EXPECT_EQ(swapChain->width(), window->width());
	EXPECT_EQ(swapChain->height(), window->height());

	swapChain->resize(0, 100);
	swapChain->resize(100, 0);
	EXPECT_EQ(swapChain->width(), window->width());
	EXPECT_EQ(swapChain->height(), window->height());
}

TEST_F(D3D12SwapChain, ResizeThenPresent)
{
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	ASSERT_NE(swapChain, nullptr);
	swapChain->resize(400, 300);
	swapChain->present();
	EXPECT_EQ(swapChain->width(), 400u);
	EXPECT_EQ(swapChain->height(), 300u);
	device->waitIdle();
}
