#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Math/Vector.h"
#include "Platform/Window.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Shader.h"
#include "RHI/SwapChain.h"
#include "Support/DeviceTest.h"

// ADR-0016, step 5: drawing with the D3D12 backend, through the RHI interface.
//
//   list.setRenderTarget(backBuffer)      where to draw
//   list.setViewport / setScissor         the whole back buffer
//   list.setPipeline(pipeline)            shaders, layout, fixed states, topology
//   list.setVertexBuffer(vertices)
//   list.draw(3)
//
// With tests/Shaders/Test.vs.hlsl (one float3 ATTRIBUTE0) and Test.ps.hlsl. What is drawn is not
// read back: the validation layer checks the commands (a missing render target, a bad vertex buffer
// view... is an error there), and the sandbox shows the triangle. The windows are hidden. These tests run
// on each backend.

namespace {
	using lattice::tests::SwapChainTest;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::Format;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::VertexAttribute;

	struct Position {
		float x, y, z;
	};
	const std::array<Position, 3> kTriangle{ { { 0.0f, 0.5f, 0.0f }, { 0.5f, -0.5f, 0.0f }, { -0.5f, -0.5f, 0.0f } } };
	const std::array<VertexAttribute, 1> kLayout{ { { 0, Format::RGB32Float, 0 } } };
	const lattice::math::Vec4 kBlue{ 0.1f, 0.2f, 0.6f, 1.0f };

	// A device, a hidden window and its swap chain, a command list, the test shaders, a pipeline
	// and a vertex buffer for one triangle, and the Renderer errors of the test.
	class GpuDraw : public SwapChainTest {
	protected:
		GpuDraw() { errorsAreFailures = false; }

		void SetUp() override
		{
			SwapChainTest::SetUp();
			if (swapChain == nullptr)
				return;
			vertexShader = lattice::rhi::loadShader(backend(), "Test", ShaderStage::Vertex);
			pixelShader = lattice::rhi::loadShader(backend(), "Test", ShaderStage::Pixel);
			ASSERT_TRUE(vertexShader.has_value());
			ASSERT_TRUE(pixelShader.has_value());

			lattice::rhi::PipelineDesc pipelineDesc;
			pipelineDesc.vertexShader = &*vertexShader;
			pipelineDesc.pixelShader = &*pixelShader;
			pipelineDesc.vertexAttributes = kLayout;
			pipelineDesc.vertexStride = sizeof(Position);
			pipelineDesc.renderTargetFormat = swapChain->format();
			pipelineDesc.name = "Test triangle";
			pipeline = device->createPipeline(pipelineDesc);
			ASSERT_FALSE(pipeline.isNull());

			lattice::rhi::BufferDesc bufferDesc;
			bufferDesc.size = sizeof(kTriangle);
			bufferDesc.stride = sizeof(Position);
			bufferDesc.initialData = kTriangle.data();
			bufferDesc.name = "Test triangle";
			vertices = device->createBuffer(bufferDesc);
			ASSERT_FALSE(vertices.isNull());
		}

		// The whole back buffer, as a viewport and as a scissor rectangle.
		lattice::rhi::Viewport fullViewport() const
		{
			return { 0.0f, 0.0f, static_cast<float>(swapChain->width()), static_cast<float>(swapChain->height()) };
		}
		lattice::rhi::Rect fullRect() const
		{
			return { 0, 0, swapChain->width(), swapChain->height() };
		}

		// One whole frame: clear, then whatever record() adds, then present.
		template<typename Record>
		void frame(Record record)
		{
			device->beginFrame();
			list->begin();
			const TextureHandle backBuffer = swapChain->currentBackBuffer();
			list->barrier(backBuffer, ResourceState::Present, ResourceState::RenderTarget);
			list->clearRenderTarget(backBuffer, kBlue);
			record(backBuffer);
			list->barrier(backBuffer, ResourceState::RenderTarget, ResourceState::Present);
			list->end();
			device->submit(*list);
			swapChain->present();
			device->endFrame();
		}

		// The triangle, drawn into target.
		void drawTriangle(TextureHandle target)
		{
			list->setRenderTarget(target);
			list->setViewport(fullViewport());
			list->setScissor(fullRect());
			list->setPipeline(pipeline);
			list->setVertexBuffer(vertices);
			list->draw(3);
		}

		std::optional<ShaderBytecode> vertexShader;
		std::optional<ShaderBytecode> pixelShader;
		PipelineHandle pipeline;
		BufferHandle vertices;
	};
}

TEST_P(GpuDraw, DrawsATriangle)
{
	frame([&](TextureHandle backBuffer) { drawTriangle(backBuffer); });
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuDraw, DrawsFrameAfterFrame)
{
	// More frames than slots: each frame sets everything again after begin().
	for (int i = 0; i < 10; ++i)
		frame([&](TextureHandle backBuffer) { drawTriangle(backBuffer); });
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuDraw, DrawsTwiceInOneFrame)
{
	// The target, viewport, scissor, pipeline and vertex buffer stay set for the next draw.
	frame([&](TextureHandle backBuffer) {
		drawTriangle(backBuffer);
		list->draw(3);
	});
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuDraw, DrawsFromAFirstVertex)
{
	frame([&](TextureHandle backBuffer) {
		drawTriangle(backBuffer);
		list->draw(2, 1);	// the last two vertices: not a whole triangle, nothing drawn, no error
	});
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuDraw, DrawsAfterAResize)
{
	frame([&](TextureHandle backBuffer) { drawTriangle(backBuffer); });
	device->waitIdle();
	swapChain->resize(640, 480);
	frame([&](TextureHandle backBuffer) { drawTriangle(backBuffer); });
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuDraw, DestroyingWhatAFrameUsesIsSafe)
{
	// Destroyed right after the frame that draws with them: released only once the GPU is done.
	frame([&](TextureHandle backBuffer) { drawTriangle(backBuffer); });
	device->destroy(vertices);
	device->destroy(pipeline);
	for (std::uint32_t i = 0; i <= lattice::rhi::kFramesInFlight; ++i)
		frame([](TextureHandle) {});
	EXPECT_TRUE(errors.empty());
}

// ---- Errors -------------------------------------------------------------------------------------

TEST_P(GpuDraw, ANullRenderTargetIsLogged)
{
	frame([&](TextureHandle) { list->setRenderTarget(TextureHandle{}); });
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Render target"), std::string::npos);
}

TEST_P(GpuDraw, ANullPipelineIsLogged)
{
	frame([&](TextureHandle) { list->setPipeline(PipelineHandle{}); });
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("pipeline"), std::string::npos);
}

TEST_P(GpuDraw, ANullVertexBufferIsLogged)
{
	frame([&](TextureHandle) { list->setVertexBuffer(BufferHandle{}); });
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("vertex buffer"), std::string::npos);
}

TEST_P(GpuDraw, ADestroyedPipelineIsLogged)
{
	device->destroy(pipeline);
	device->waitIdle();
	frame([&](TextureHandle) { list->setPipeline(pipeline); });
	EXPECT_EQ(errors.size(), 1u);
}

LATTICE_TEST_ON_STARTED_BACKENDS(GpuDraw);
