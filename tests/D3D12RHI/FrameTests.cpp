#include <gtest/gtest.h>

#include "Math/Vector.h"
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "D3D12/Device.h"
#include "D3D12/Texture.h"
#include "Logging/Logger.h"
#include "Platform/Window.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/SwapChain.h"

// ADR-0016, step 3: a frame of the D3D12 backend, through the RHI interface.
//
//   device.beginFrame()                       wait for the slot of kFramesInFlight frames ago
//   list.begin()                              record into the allocator of that slot
//   list.barrier(backBuffer, Present, RenderTarget)
//   list.clearRenderTarget(backBuffer, colour)
//   list.barrier(backBuffer, RenderTarget, Present)
//   list.end()
//   device.submit(list)
//   swapChain.present()
//   device.endFrame()                         signal the fence, next slot
//
// The debug layer is on in debug builds: a wrong barrier or a reset of an allocator still in use
// raises an exception there, which fails the test. The windows are hidden. These tests need a GPU
// that runs Direct3D 12; on a machine without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::platform::Window;
	using lattice::platform::WindowDesc;
	using lattice::rhi::ResourceState;

	const lattice::math::Vec4 kBlue{ 0.1f, 0.2f, 0.6f, 1.0f };

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category category, std::string_view msg, std::string_view) override
		{
			if (category == Category::Renderer && level >= Level::Error)
				_errors.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
	};

	// A D3D12 device, a hidden window and its swap chain, and the Renderer errors of the test.
	class D3D12Frame : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));

			WindowDesc desc;
			desc.title = "Lattice test";
			desc.width = 320;
			desc.height = 200;
			desc.visible = false;
			window = Window::create(desc);
			ASSERT_NE(window, nullptr);

			device = lattice::d3d12::Device::create();
			if (device == nullptr)
				GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
			swapChain = device->createSwapChain(*window);
			ASSERT_NE(swapChain, nullptr);
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);
		}

		void TearDown() override
		{
			// The GPU may still run the last frame: wait before the list and the swap chain go
			// (destroying an allocator in use is an error of the debug layer).
			if (device != nullptr)
				device->waitIdle();
			list.reset();
			swapChain.reset();

			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		lattice::d3d12::Device& d3d12Device() { return static_cast<lattice::d3d12::Device&>(*device); }

		// One whole frame: the back buffer cleared to colour, then presented.
		void clearFrame(const lattice::math::Vec4& colour)
		{
			device->beginFrame();
			list->begin();
			const lattice::rhi::TextureHandle backBuffer = swapChain->currentBackBuffer();
			list->barrier(backBuffer, ResourceState::Present, ResourceState::RenderTarget);
			list->clearRenderTarget(backBuffer, colour);
			list->barrier(backBuffer, ResourceState::RenderTarget, ResourceState::Present);
			list->end();
			device->submit(*list);
			swapChain->present();
			device->endFrame();
		}

		std::vector<std::string> errors;
		std::unique_ptr<Window> window;
		std::unique_ptr<lattice::rhi::Device> device;
		std::unique_ptr<lattice::rhi::SwapChain> swapChain;
		std::unique_ptr<lattice::rhi::CommandList> list;	// created closed in SetUp

	private:
		Level _previousLevel{ Level::Info };
	};
}

// ---- createCommandList --------------------------------------------------------------------------

TEST_F(D3D12Frame, TheDeviceCreatesACommandList)
{
	const std::unique_ptr<lattice::rhi::CommandList> other = device->createCommandList();
	EXPECT_NE(other, nullptr);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Frame, ACommandListCanBeDestroyedWithoutRecording)
{
	{
		const std::unique_ptr<lattice::rhi::CommandList> other = device->createCommandList();
		ASSERT_NE(other, nullptr);
	}
	EXPECT_TRUE(errors.empty());
}

// ---- Frame slots --------------------------------------------------------------------------------

TEST_F(D3D12Frame, TheFirstFrameIsSlotZero)
{
	EXPECT_EQ(d3d12Device().frameIndex(), 0u);
}

TEST_F(D3D12Frame, TheSlotsTakeTurnsAtEachEndOfFrame)
{
	for (std::uint32_t frame = 0; frame < 5; ++frame) {
		EXPECT_EQ(d3d12Device().frameIndex(), frame % lattice::rhi::kFramesInFlight);
		device->beginFrame();
		device->endFrame();
	}
}

TEST_F(D3D12Frame, AFrameWithNothingSubmittedWorks)
{
	device->beginFrame();
	swapChain->present();
	device->endFrame();
	EXPECT_TRUE(errors.empty());
}

// ---- Recording and submitting -------------------------------------------------------------------

TEST_F(D3D12Frame, AnEmptyListCanBeSubmitted)
{
	device->beginFrame();
	list->begin();
	list->end();
	device->submit(*list);
	device->endFrame();
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Frame, ClearsTheBackBuffer)
{
	clearFrame(kBlue);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Frame, ClearsFrameAfterFrame)
{
	// More frames than slots: each allocator is reset after the GPU has run its last frame.
	for (int frame = 0; frame < 10; ++frame) {
		const float shade = static_cast<float>(frame) / 10.0f;
		clearFrame({ shade, shade, shade, 1.0f });
	}
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Frame, ClearsAfterAResize)
{
	clearFrame(kBlue);
	device->waitIdle();
	swapChain->resize(640, 480);
	clearFrame(kBlue);
	clearFrame(kBlue);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Frame, TwoListsInTheSameFrame)
{
	// The first one makes the back buffer a render target and clears it, the second gives it back.
	const std::unique_ptr<lattice::rhi::CommandList> first = device->createCommandList();
	const std::unique_ptr<lattice::rhi::CommandList> second = device->createCommandList();
	ASSERT_NE(first, nullptr);
	ASSERT_NE(second, nullptr);

	for (int frame = 0; frame < 3; ++frame) {
		device->beginFrame();
		const lattice::rhi::TextureHandle backBuffer = swapChain->currentBackBuffer();
		first->begin();
		first->barrier(backBuffer, ResourceState::Present, ResourceState::RenderTarget);
		first->clearRenderTarget(backBuffer, kBlue);
		first->end();
		second->begin();
		second->barrier(backBuffer, ResourceState::RenderTarget, ResourceState::Present);
		second->end();
		device->submit(*first);
		device->submit(*second);
		swapChain->present();
		device->endFrame();
	}
	device->waitIdle();	// first and second are destroyed at the end of the test, before TearDown
	EXPECT_TRUE(errors.empty());
}

// ---- Errors -------------------------------------------------------------------------------------

TEST_F(D3D12Frame, ABarrierOnANullTextureIsLoggedAndSkipped)
{
	device->beginFrame();
	list->begin();
	list->barrier(lattice::rhi::TextureHandle{}, ResourceState::Present, ResourceState::RenderTarget);
	list->end();
	device->submit(*list);
	device->endFrame();

	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Barrier"), std::string::npos);
}

TEST_F(D3D12Frame, AClearOfADestroyedTextureIsLoggedAndSkipped)
{
	const lattice::rhi::TextureHandle texture = d3d12Device().addTexture(lattice::d3d12::Texture{});
	d3d12Device().removeTexture(texture);

	device->beginFrame();
	list->begin();
	list->clearRenderTarget(texture, kBlue);
	list->end();
	device->submit(*list);
	device->endFrame();

	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("destroyed"), std::string::npos);
}

TEST_F(D3D12Frame, AClearOfATextureWithoutAViewIsLoggedAndSkipped)
{
	const lattice::rhi::TextureHandle texture = d3d12Device().addTexture(lattice::d3d12::Texture{});

	device->beginFrame();
	list->begin();
	list->clearRenderTarget(texture, kBlue);
	list->end();
	device->submit(*list);
	device->endFrame();
	d3d12Device().removeTexture(texture);

	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("not a render target"), std::string::npos);
}
