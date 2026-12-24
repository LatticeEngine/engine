#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "D3D12/Buffer.h"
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

// ADR-0019, step 2: index buffers and indexed draws with the D3D12 backend.
//
//   list.setVertexBuffer(vertices)        4 corners
//   list.setIndexBuffer(indices)          6 indices: 2 triangles
//   list.drawIndexed(6)
//
// The stride of an index buffer gives the type of its indices: 2 bytes (uint16) or 4 (uint32).
// What is drawn is not read back: the debug layer checks the commands, the tests check what the
// command list refuses. These tests need a GPU that runs Direct3D 12; on a machine without one,
// they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::platform::Window;
	using lattice::platform::WindowDesc;
	using lattice::rhi::Backend;
	using lattice::rhi::BufferDesc;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::BufferUsage;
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
	// A square: 4 vertices, shared by the 2 triangles the indices describe, both clockwise.
	const std::array<Position, 4> kSquare{ {
		{ -0.5f, 0.5f, 0.0f }, { 0.5f, 0.5f, 0.0f }, { 0.5f, -0.5f, 0.0f }, { -0.5f, -0.5f, 0.0f } } };
	const std::array<std::uint16_t, 6> kIndices16{ 0, 1, 2, 0, 2, 3 };
	const std::array<std::uint32_t, 6> kIndices32{ 0, 1, 2, 0, 2, 3 };
	const std::array<VertexAttribute, 1> kLayout{ { { "POSITION", Format::RGB32Float, 0 } } };
	const lattice::math::Vec4 kBlue{ 0.1f, 0.2f, 0.6f, 1.0f };

	template<typename Index, std::size_t N>
	BufferDesc indexDesc(const std::array<Index, N>& indices)
	{
		BufferDesc desc;
		desc.usage = BufferUsage::Index;
		desc.size = sizeof(indices);
		desc.stride = sizeof(Index);
		desc.initialData = indices.data();
		desc.name = "Test indices";
		return desc;
	}

	// A device, a hidden window and its swap chain, a command list, the test shaders, a pipeline,
	// a vertex buffer and an index buffer for one square, and the Renderer errors of the test.
	class D3D12Index : public ::testing::Test {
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
			pipelineDesc.name = "Test square";
			pipeline = device->createPipeline(pipelineDesc);
			ASSERT_FALSE(pipeline.isNull());

			BufferDesc bufferDesc;
			bufferDesc.size = sizeof(kSquare);
			bufferDesc.stride = sizeof(Position);
			bufferDesc.initialData = kSquare.data();
			bufferDesc.name = "Test square";
			vertices = device->createBuffer(bufferDesc);
			ASSERT_FALSE(vertices.isNull());

			indices = device->createBuffer(indexDesc(kIndices16));
			ASSERT_FALSE(indices.isNull());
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

		// Everything an indexed draw needs, except the index buffer.
		void setUpDraw(TextureHandle target)
		{
			list->setRenderTarget(target);
			list->setViewport(fullViewport());
			list->setScissor(fullRect());
			list->setPipeline(pipeline);
			list->setVertexBuffer(vertices);
		}

		// Whether one of the errors contains text.
		bool logged(std::string_view text) const
		{
			for (const std::string& error : errors)
				if (error.find(text) != std::string::npos)
					return true;
			return false;
		}

		std::vector<std::string> errors;
		std::unique_ptr<Window> window;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::SwapChain> swapChain;
		std::unique_ptr<lattice::rhi::CommandList> list;
		std::optional<ShaderBytecode> vertexShader;
		std::optional<ShaderBytecode> pixelShader;
		PipelineHandle pipeline;
		BufferHandle vertices;
		BufferHandle indices;		// kIndices16

	private:
		Level _previousLevel{ Level::Info };
	};
}

// ---- Creating an index buffer ----------------------------------------------------------------------

TEST_F(D3D12Index, ABufferRemembersItsUsage)
{
	EXPECT_EQ(device->buffer(vertices)->usage, BufferUsage::Vertex);
	EXPECT_EQ(device->buffer(indices)->usage, BufferUsage::Index);
}

TEST_F(D3D12Index, IndicesOf2And4BytesAreAccepted)
{
	EXPECT_FALSE(device->createBuffer(indexDesc(kIndices16)).isNull());
	EXPECT_FALSE(device->createBuffer(indexDesc(kIndices32)).isNull());
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Index, AnotherStrideIsRefused)
{
	for (const std::uint32_t stride : { 0u, 1u, 3u, 8u }) {
		errors.clear();
		BufferDesc desc = indexDesc(kIndices16);
		desc.stride = stride;
		EXPECT_TRUE(device->createBuffer(desc).isNull()) << "stride " << stride;
		ASSERT_EQ(errors.size(), 1u) << "stride " << stride;
		EXPECT_NE(errors[0].find("Test indices"), std::string::npos);	// names the buffer
	}
}

TEST_F(D3D12Index, AVertexBufferKeepsAnyStride)
{
	// The rule is for index buffers only.
	BufferDesc desc;
	desc.size = 24;
	desc.stride = 24;
	EXPECT_FALSE(device->createBuffer(desc).isNull());
	EXPECT_TRUE(errors.empty());
}

// ---- Drawing ----------------------------------------------------------------------------------------

TEST_F(D3D12Index, DrawsWith16BitIndices)
{
	frame([&](TextureHandle backBuffer) {
		setUpDraw(backBuffer);
		list->setIndexBuffer(indices);
		list->drawIndexed(6);
	});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Index, DrawsWith32BitIndices)
{
	const BufferHandle wide = device->createBuffer(indexDesc(kIndices32));
	ASSERT_FALSE(wide.isNull());
	frame([&](TextureHandle backBuffer) {
		setUpDraw(backBuffer);
		list->setIndexBuffer(wide);
		list->drawIndexed(6);
	});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Index, DrawsAPartOfTheIndices)
{
	// The second triangle, up to the very last index; then with a base vertex.
	frame([&](TextureHandle backBuffer) {
		setUpDraw(backBuffer);
		list->setIndexBuffer(indices);
		list->drawIndexed(3, 3);
		list->drawIndexed(3, 0, 1);		// vertices 1, 2, 3
	});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Index, DrawAndDrawIndexedMixInOneFrame)
{
	frame([&](TextureHandle backBuffer) {
		setUpDraw(backBuffer);
		list->setIndexBuffer(indices);
		list->draw(3);
		list->drawIndexed(6);
		list->draw(3, 1);
	});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Index, DrawsFrameAfterFrame)
{
	for (int i = 0; i < 5; ++i) {
		frame([&](TextureHandle backBuffer) {
			setUpDraw(backBuffer);
			list->setIndexBuffer(indices);
			list->drawIndexed(6);
		});
	}
	EXPECT_TRUE(errors.empty());
}

// ---- What setIndexBuffer and setVertexBuffer refuse ----------------------------------------------------

TEST_F(D3D12Index, ANullIndexBufferIsLogged)
{
	frame([&](TextureHandle) { list->setIndexBuffer(BufferHandle{}); });
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_TRUE(logged("index buffer"));
}

TEST_F(D3D12Index, ADestroyedIndexBufferIsLogged)
{
	device->destroy(indices);
	device->waitIdle();
	frame([&](TextureHandle) { list->setIndexBuffer(indices); });
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_TRUE(logged("index buffer"));
}

TEST_F(D3D12Index, AVertexBufferIsNotAnIndexBuffer)
{
	frame([&](TextureHandle) { list->setIndexBuffer(vertices); });
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_TRUE(logged("index buffer"));
}

TEST_F(D3D12Index, AnIndexBufferIsNotAVertexBuffer)
{
	frame([&](TextureHandle) { list->setVertexBuffer(indices); });
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_TRUE(logged("vertex buffer"));
}

// ---- What drawIndexed refuses: it logs one error and skips the draw --------------------------------------

TEST_F(D3D12Index, WithoutAnIndexBufferTheDrawIsSkipped)
{
	frame([&](TextureHandle backBuffer) {
		setUpDraw(backBuffer);
		list->drawIndexed(6);
	});
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_TRUE(logged("Draw skipped"));
	EXPECT_TRUE(logged("index buffer"));
}

TEST_F(D3D12Index, WithoutAPipelineTheDrawIsSkipped)
{
	// The same check as draw().
	frame([&](TextureHandle) {
		list->setIndexBuffer(indices);
		list->drawIndexed(6);
	});
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_TRUE(logged("Draw skipped"));
	EXPECT_TRUE(logged("pipeline"));
}

TEST_F(D3D12Index, PastTheLastIndexTheDrawIsSkipped)
{
	frame([&](TextureHandle backBuffer) {
		setUpDraw(backBuffer);
		list->setIndexBuffer(indices);
		list->drawIndexed(7);
		list->drawIndexed(3, 4);
	});
	EXPECT_EQ(errors.size(), 2u);
	EXPECT_TRUE(logged("Draw skipped"));
}

TEST_F(D3D12Index, ARangeThatOverflows32BitsIsSkipped)
{
	// firstIndex + indexCount is 2 once wrapped to 32 bits: it must be added in 64.
	frame([&](TextureHandle backBuffer) {
		setUpDraw(backBuffer);
		list->setIndexBuffer(indices);
		list->drawIndexed(3, std::numeric_limits<std::uint32_t>::max());
	});
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_TRUE(logged("Draw skipped"));
}

TEST_F(D3D12Index, BeginForgetsTheIndexBuffer)
{
	frame([&](TextureHandle) { list->setIndexBuffer(indices); });
	EXPECT_TRUE(errors.empty());
	frame([&](TextureHandle backBuffer) {
		setUpDraw(backBuffer);
		list->drawIndexed(6);
	});
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_TRUE(logged("index buffer"));
}
