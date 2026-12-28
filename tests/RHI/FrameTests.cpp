#include <gtest/gtest.h>

#include "Math/Vector.h"
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Platform/Window.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/SwapChain.h"
#include "Support/DeviceTest.h"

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
// The validation layer is on in debug builds: a wrong barrier or a reset of memory still in use
// fails the test. The windows are hidden. These tests run on each backend.

namespace {
	using lattice::tests::SwapChainTest;
	using lattice::rhi::ResourceState;

	const lattice::math::Vec4 kBlue{ 0.1f, 0.2f, 0.6f, 1.0f };

	// A D3D12 device, a hidden window and its swap chain, and the Renderer errors of the test.
	class GpuFrame : public SwapChainTest {
	protected:
		GpuFrame() { errorsAreFailures = false; }

		lattice::rhi::TextureHandle createDepth()
		{
			lattice::rhi::TextureDesc desc;
			desc.format = lattice::rhi::Format::D32Float;
			desc.width = 4;
			desc.height = 4;
			return device->createTexture(desc);
		}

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
	};
}

// ---- createCommandList --------------------------------------------------------------------------

TEST_P(GpuFrame, TheDeviceCreatesACommandList)
{
	const std::unique_ptr<lattice::rhi::CommandList> other = device->createCommandList();
	EXPECT_NE(other, nullptr);
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuFrame, ACommandListCanBeDestroyedWithoutRecording)
{
	{
		const std::unique_ptr<lattice::rhi::CommandList> other = device->createCommandList();
		ASSERT_NE(other, nullptr);
	}
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuFrame, AFrameWithNothingSubmittedWorks)
{
	device->beginFrame();
	swapChain->present();
	device->endFrame();
	EXPECT_TRUE(errors.empty());
}

// ---- Recording and submitting -------------------------------------------------------------------

TEST_P(GpuFrame, AnEmptyListCanBeSubmitted)
{
	device->beginFrame();
	list->begin();
	list->end();
	device->submit(*list);
	device->endFrame();
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuFrame, ClearsTheBackBuffer)
{
	clearFrame(kBlue);
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuFrame, ClearsFrameAfterFrame)
{
	// More frames than slots: each allocator is reset after the GPU has run its last frame.
	for (int frame = 0; frame < 10; ++frame) {
		const float shade = static_cast<float>(frame) / 10.0f;
		clearFrame({ shade, shade, shade, 1.0f });
	}
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuFrame, ClearsAfterAResize)
{
	clearFrame(kBlue);
	device->waitIdle();
	swapChain->resize(640, 480);
	clearFrame(kBlue);
	clearFrame(kBlue);
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuFrame, TwoListsInTheSameFrame)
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

TEST_P(GpuFrame, ABarrierOnANullTextureIsLoggedAndSkipped)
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

TEST_P(GpuFrame, AClearOfADestroyedTextureIsLoggedAndSkipped)
{
	const lattice::rhi::TextureHandle texture = createDepth();
	device->destroy(texture);
	device->waitIdle();

	device->beginFrame();
	list->begin();
	list->clearRenderTarget(texture, kBlue);
	list->end();
	device->submit(*list);
	device->endFrame();

	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("destroyed"), std::string::npos);
}

TEST_P(GpuFrame, AClearOfADepthTargetIsLoggedAndSkipped)
{
	const lattice::rhi::TextureHandle texture = createDepth();

	device->beginFrame();
	list->begin();
	list->clearRenderTarget(texture, kBlue);
	list->end();
	device->submit(*list);
	device->endFrame();

	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("not a render target"), std::string::npos);
}

LATTICE_TEST_ON_EACH_BACKEND(GpuFrame);
