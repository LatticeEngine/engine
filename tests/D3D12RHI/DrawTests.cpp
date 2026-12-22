#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "Math/Vector.h"
#include "Platform/Window.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Shader.h"
#include "RHI/SwapChain.h"

// ADR-0016, step 5: drawing with the D3D12 backend, through the RHI interface.
//
//   list.setRenderTarget(backBuffer)      where to draw
//   list.setViewport / setScissor         the whole back buffer
//   list.setPipeline(pipeline)            shaders, layout, fixed states, topology
//   list.setVertexBuffer(vertices)
//   list.draw(3)
//
// With tests/Shaders/Test.vs.hlsl (one float3 POSITION) and Test.ps.hlsl. What is drawn is not read
// back: the debug layer checks the commands (a missing render target, a bad vertex buffer view...
// is an error there), and the sandbox shows the triangle. The windows are hidden. These tests need
// a GPU that runs Direct3D 12; on a machine without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::platform::Window;
	using lattice::platform::WindowDesc;
	using lattice::rhi::Backend;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::Format;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::VertexAttribute;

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

	struct Position {
		float x, y, z;
	};
	const std::array<Position, 3> kTriangle{ { { 0.0f, 0.5f, 0.0f }, { 0.5f, -0.5f, 0.0f }, { -0.5f, -0.5f, 0.0f } } };
	const std::array<VertexAttribute, 1> kLayout{ { { "POSITION", Format::RGB32Float, 0 } } };
	const lattice::math::Vec4 kBlue{ 0.1f, 0.2f, 0.6f, 1.0f };

	// A device, a hidden window and its swap chain, a command list, the test shaders, a pipeline
	// and a vertex buffer for one triangle, and the Renderer errors of the test.
	class D3D12Draw : public ::testing::Test {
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

			vertexShader = lattice::rhi::loadShader(Backend::D3D12, "Test", ShaderStage::Vertex);
			pixelShader = lattice::rhi::loadShader(Backend::D3D12, "Test", ShaderStage::Pixel);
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

		void TearDown() override
		{
			if (device != nullptr)
				device->waitIdle();
			list.reset();
			swapChain.reset();
			device.reset();

			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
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

		std::vector<std::string> errors;
		std::unique_ptr<Window> window;
		std::unique_ptr<lattice::rhi::Device> device;
		std::unique_ptr<lattice::rhi::SwapChain> swapChain;
		std::unique_ptr<lattice::rhi::CommandList> list;
		std::optional<ShaderBytecode> vertexShader;
		std::optional<ShaderBytecode> pixelShader;
		PipelineHandle pipeline;
		BufferHandle vertices;

	private:
		Level _previousLevel{ Level::Info };
	};
}

TEST_F(D3D12Draw, DrawsATriangle)
{
	frame([&](TextureHandle backBuffer) { drawTriangle(backBuffer); });
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Draw, DrawsFrameAfterFrame)
{
	// More frames than slots: each frame sets everything again after begin().
	for (int i = 0; i < 10; ++i)
		frame([&](TextureHandle backBuffer) { drawTriangle(backBuffer); });
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Draw, DrawsTwiceInOneFrame)
{
	// The target, viewport, scissor, pipeline and vertex buffer stay set for the next draw.
	frame([&](TextureHandle backBuffer) {
		drawTriangle(backBuffer);
		list->draw(3);
	});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Draw, DrawsFromAFirstVertex)
{
	frame([&](TextureHandle backBuffer) {
		drawTriangle(backBuffer);
		list->draw(2, 1);	// the last two vertices: not a whole triangle, nothing drawn, no error
	});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Draw, DrawsAfterAResize)
{
	frame([&](TextureHandle backBuffer) { drawTriangle(backBuffer); });
	device->waitIdle();
	swapChain->resize(640, 480);
	frame([&](TextureHandle backBuffer) { drawTriangle(backBuffer); });
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Draw, DestroyingWhatAFrameUsesIsSafe)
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

TEST_F(D3D12Draw, ANullRenderTargetIsLogged)
{
	frame([&](TextureHandle) { list->setRenderTarget(TextureHandle{}); });
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Render target"), std::string::npos);
}

TEST_F(D3D12Draw, ANullPipelineIsLogged)
{
	frame([&](TextureHandle) { list->setPipeline(PipelineHandle{}); });
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("pipeline"), std::string::npos);
}

TEST_F(D3D12Draw, ANullVertexBufferIsLogged)
{
	frame([&](TextureHandle) { list->setVertexBuffer(BufferHandle{}); });
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("vertex buffer"), std::string::npos);
}

TEST_F(D3D12Draw, ADestroyedPipelineIsLogged)
{
	device->destroy(pipeline);
	device->waitIdle();
	frame([&](TextureHandle) { list->setPipeline(pipeline); });
	EXPECT_EQ(errors.size(), 1u);
}
