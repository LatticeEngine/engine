#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/CommandList.h"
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
#include "RHI/Texture.h"

// ADR-0019, step 4: depth and culling in the pipelines and the command list.
//
//   list.setRenderTarget(backBuffer, depth)
//   list.clearDepth(depth)
//   list.setPipeline(pipeline)            depthFormat, depthTest, depthWrite, cullMode
//
// The image is not read back, but the GPU counts the pixels a draw really writes (an occlusion
// query): enough to see what is culled and what is hidden. These tests need a GPU that runs
// Direct3D 12; on a machine without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Backend;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::CullMode;
	using lattice::rhi::Format;
	using lattice::rhi::PipelineDesc;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::TextureDesc;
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
	// Three squares over the middle of the screen, 6 vertices each. Reversed-Z: a greater depth is
	// closer.
	const std::array<Position, 18> kSquares{ {
		// Near, clockwise.
		{ -0.5f, 0.5f, 0.75f }, { 0.5f, 0.5f, 0.75f }, { 0.5f, -0.5f, 0.75f },
		{ -0.5f, 0.5f, 0.75f }, { 0.5f, -0.5f, 0.75f }, { -0.5f, -0.5f, 0.75f },
		// Far, clockwise.
		{ -0.5f, 0.5f, 0.25f }, { 0.5f, 0.5f, 0.25f }, { 0.5f, -0.5f, 0.25f },
		{ -0.5f, 0.5f, 0.25f }, { 0.5f, -0.5f, 0.25f }, { -0.5f, -0.5f, 0.25f },
		// Near, counter-clockwise: seen from the back.
		{ -0.5f, 0.5f, 0.75f }, { 0.5f, -0.5f, 0.75f }, { 0.5f, 0.5f, 0.75f },
		{ -0.5f, 0.5f, 0.75f }, { -0.5f, -0.5f, 0.75f }, { 0.5f, -0.5f, 0.75f },
	} };
	constexpr std::uint32_t kNear = 0;
	constexpr std::uint32_t kFar = 6;
	constexpr std::uint32_t kNearBack = 12;

	const std::array<VertexAttribute, 1> kLayout{ { { "POSITION", Format::RGB32Float, 0 } } };
	const lattice::math::Vec4 kBlue{ 0.1f, 0.2f, 0.6f, 1.0f };

	// A device, a hidden window and its swap chain, a depth target of its size, a command list,
	// the squares, and the Renderer errors of the test.
	class D3D12Depth : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));

			lattice::platform::WindowDesc desc;
			desc.title = "Lattice test";
			desc.width = 320;
			desc.height = 200;
			desc.visible = false;
			window = lattice::platform::Window::create(desc);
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

			lattice::rhi::BufferDesc bufferDesc;
			bufferDesc.size = sizeof(kSquares);
			bufferDesc.stride = sizeof(Position);
			bufferDesc.initialData = kSquares.data();
			bufferDesc.name = "Test squares";
			vertices = device->createBuffer(bufferDesc);
			ASSERT_FALSE(vertices.isNull());

			depth = createDepth();
			ASSERT_FALSE(depth.isNull());

			createQuery();
		}

		void TearDown() override
		{
			if (device != nullptr)
				device->waitIdle();
			_queryHeap.Reset();
			_queryResult.Reset();
			list.reset();
			swapChain.reset();
			device.reset();

			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		TextureHandle createDepth()
		{
			TextureDesc desc;
			desc.format = Format::D32Float;
			desc.width = swapChain->width();
			desc.height = swapChain->height();
			desc.name = "Test depth";
			return device->createTexture(desc);
		}

		// A valid desc that draws with a depth target; the rest is the default.
		PipelineDesc depthDesc() const
		{
			PipelineDesc desc;
			desc.vertexShader = &*vertexShader;
			desc.pixelShader = &*pixelShader;
			desc.vertexAttributes = kLayout;
			desc.vertexStride = sizeof(Position);
			desc.renderTargetFormat = swapChain->format();
			desc.depthFormat = Format::D32Float;
			desc.name = "Test pipeline";
			return desc;
		}

		// The same without a depth target.
		PipelineDesc flatDesc() const
		{
			PipelineDesc desc = depthDesc();
			desc.depthFormat = Format::Unknown;
			return desc;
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

		// The viewport, the scissor and the vertices.
		void setUpDraw()
		{
			const std::uint32_t width = swapChain->width();
			const std::uint32_t height = swapChain->height();
			list->setViewport({ 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height) });
			list->setScissor({ 0, 0, width, height });
			list->setVertexBuffer(vertices);
		}

		void drawSquare(PipelineHandle pipeline, std::uint32_t square)
		{
			list->setPipeline(pipeline);
			list->draw(6, square);
		}

		// How many pixels the draws of counted() write, after the ones of before(), in a frame that
		// starts with a cleared depth target.
		template<typename Before, typename Counted>
		std::uint64_t pixels(Before before, Counted counted)
		{
			ID3D12GraphicsCommandList& native = static_cast<lattice::d3d12::CommandList&>(*list).native();
			frame([&](TextureHandle backBuffer) {
				list->setRenderTarget(backBuffer, depth);
				list->clearDepth(depth);
				setUpDraw();
				before();
				native.BeginQuery(_queryHeap.Get(), D3D12_QUERY_TYPE_OCCLUSION, 0);
				counted();
				native.EndQuery(_queryHeap.Get(), D3D12_QUERY_TYPE_OCCLUSION, 0);
				native.ResolveQueryData(_queryHeap.Get(), D3D12_QUERY_TYPE_OCCLUSION, 0, 1, _queryResult.Get(), 0);
			});
			device->waitIdle();

			std::uint64_t* mapped = nullptr;
			const D3D12_RANGE all{ 0, sizeof(std::uint64_t) };
			if (FAILED(_queryResult->Map(0, &all, reinterpret_cast<void**>(&mapped)))) {
				ADD_FAILURE() << "could not read the query";
				return 0;
			}
			const std::uint64_t count = *mapped;
			const D3D12_RANGE none{ 0, 0 };
			_queryResult->Unmap(0, &none);
			return count;
		}

		// How many pixels one square writes on a cleared depth target.
		std::uint64_t pixels(PipelineHandle pipeline, std::uint32_t square)
		{
			return pixels([] {}, [&] { drawSquare(pipeline, square); });
		}

		// A whole square: half the width by half the height.
		std::uint64_t wholeSquare() const
		{
			return std::uint64_t{ swapChain->width() / 2 } * (swapChain->height() / 2);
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
		std::unique_ptr<lattice::platform::Window> window;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::SwapChain> swapChain;
		std::unique_ptr<lattice::rhi::CommandList> list;
		std::optional<ShaderBytecode> vertexShader;
		std::optional<ShaderBytecode> pixelShader;
		BufferHandle vertices;
		TextureHandle depth;

	private:
		// The query and the memory the GPU copies its result to.
		void createQuery()
		{
			D3D12_QUERY_HEAP_DESC queryDesc{};
			queryDesc.Type = D3D12_QUERY_HEAP_TYPE_OCCLUSION;
			queryDesc.Count = 1;
			ASSERT_TRUE(SUCCEEDED(device->nativeDevice().CreateQueryHeap(&queryDesc, IID_PPV_ARGS(&_queryHeap))));

			D3D12_HEAP_PROPERTIES heap{};
			heap.Type = D3D12_HEAP_TYPE_READBACK;
			D3D12_RESOURCE_DESC desc{};
			desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
			desc.Width = sizeof(std::uint64_t);
			desc.Height = 1;
			desc.DepthOrArraySize = 1;
			desc.MipLevels = 1;
			desc.SampleDesc.Count = 1;
			desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
			ASSERT_TRUE(SUCCEEDED(device->nativeDevice().CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
				D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&_queryResult))));
		}

		Microsoft::WRL::ComPtr<ID3D12QueryHeap> _queryHeap;
		Microsoft::WRL::ComPtr<ID3D12Resource> _queryResult;
		Level _previousLevel{ Level::Info };
	};
}

// ---- The description ----------------------------------------------------------------------------

TEST(RHIPipelineDesc, TestsAndWritesDepthAndCullsBackFacesByDefault)
{
	const PipelineDesc desc;
	EXPECT_EQ(desc.depthFormat, Format::Unknown);
	EXPECT_TRUE(desc.depthTest);
	EXPECT_TRUE(desc.depthWrite);
	EXPECT_EQ(desc.cullMode, CullMode::Back);
	EXPECT_EQ(desc.depthCompare, lattice::rhi::DepthCompare::Greater);
}

// ---- Creating a pipeline ------------------------------------------------------------------------

TEST_F(D3D12Depth, APipelineCanUseADepthTargetOrNot)
{
	EXPECT_FALSE(device->createPipeline(depthDesc()).isNull());
	EXPECT_FALSE(device->createPipeline(flatDesc()).isNull());
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Depth, WritingDepthWithoutTestingItIsAnError)
{
	PipelineDesc desc = depthDesc();
	desc.depthTest = false;
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Test pipeline"), std::string::npos);
}

TEST_F(D3D12Depth, TheDepthStatesAreIgnoredWithoutADepthFormat)
{
	PipelineDesc desc = flatDesc();
	desc.depthTest = false;		// with depthWrite: an error if there was a depth target
	EXPECT_FALSE(device->createPipeline(desc).isNull());
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Depth, ADepthFormatThatIsNotOneIsAnError)
{
	PipelineDesc desc = depthDesc();
	desc.depthFormat = Format::RGBA8Unorm;
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Test pipeline"), std::string::npos);
}

// ---- Culling ------------------------------------------------------------------------------------

TEST_F(D3D12Depth, CullBackHidesCounterClockwiseTriangles)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());	// Back is the default
	EXPECT_EQ(pixels(pipeline, kNear), wholeSquare());
	EXPECT_EQ(pixels(pipeline, kNearBack), 0u);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Depth, CullFrontHidesClockwiseTriangles)
{
	PipelineDesc desc = depthDesc();
	desc.cullMode = CullMode::Front;
	const PipelineHandle pipeline = device->createPipeline(desc);
	EXPECT_EQ(pixels(pipeline, kNear), 0u);
	EXPECT_EQ(pixels(pipeline, kNearBack), wholeSquare());
}

TEST_F(D3D12Depth, CullNoneHidesNothing)
{
	PipelineDesc desc = depthDesc();
	desc.cullMode = CullMode::None;
	const PipelineHandle pipeline = device->createPipeline(desc);
	EXPECT_EQ(pixels(pipeline, kNear), wholeSquare());
	EXPECT_EQ(pixels(pipeline, kNearBack), wholeSquare());
}

// ---- The depth test -----------------------------------------------------------------------------

TEST_F(D3D12Depth, WhatIsBehindIsHidden)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kNear); }, [&] { drawSquare(pipeline, kFar); }), 0u);
}

TEST_F(D3D12Depth, WhatIsInFrontIsDrawn)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kFar); }, [&] { drawSquare(pipeline, kNear); }), wholeSquare());
}

TEST_F(D3D12Depth, WithoutTheTestWhatIsBehindIsDrawn)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	PipelineDesc desc = depthDesc();
	desc.depthTest = false;
	desc.depthWrite = false;
	const PipelineHandle noTest = device->createPipeline(desc);
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kNear); }, [&] { drawSquare(noTest, kFar); }), wholeSquare());
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Depth, WithoutTheWriteNothingIsHiddenLater)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	PipelineDesc desc = depthDesc();
	desc.depthWrite = false;
	const PipelineHandle noWrite = device->createPipeline(desc);
	EXPECT_EQ(pixels([&] { drawSquare(noWrite, kNear); }, [&] { drawSquare(pipeline, kFar); }), wholeSquare());
}

// ---- Depth first, then the colours (ADR-0023) ----------------------------------------------------

TEST_F(D3D12Depth, EqualOnlyKeepsTheSameDepth)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	PipelineDesc desc = depthDesc();
	desc.depthWrite = false;
	desc.depthCompare = lattice::rhi::DepthCompare::Equal;
	const PipelineHandle again = device->createPipeline(desc);
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kNear); }, [&] { drawSquare(again, kNear); }), wholeSquare());
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kNear); }, [&] { drawSquare(again, kFar); }), 0u);	// behind
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kFar); }, [&] { drawSquare(again, kNear); }), 0u);	// in front
	EXPECT_EQ(pixels(again, kNear), 0u);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Depth, AlwaysReplacesTheDepth)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	PipelineDesc desc = depthDesc();
	desc.depthCompare = lattice::rhi::DepthCompare::Always;
	const PipelineHandle always = device->createPipeline(desc);
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kNear); }, [&] { drawSquare(always, kFar); }), wholeSquare());	// even behind
	// The far depth is now the one there: what is near is drawn again.
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kNear); drawSquare(always, kFar); }, [&] { drawSquare(pipeline, kNear); }), wholeSquare());
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Depth, APassCanOnlyWriteDepth)
{
	PipelineDesc desc = depthDesc();
	desc.renderTargetFormat = Format::Unknown;
	const PipelineHandle withPixelShader = device->createPipeline(desc);
	desc.pixelShader = nullptr;
	const PipelineHandle depthOnly = device->createPipeline(desc);
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	ASSERT_FALSE(withPixelShader.isNull());
	ASSERT_FALSE(depthOnly.isNull());
	for (const PipelineHandle first : { withPixelShader, depthOnly }) {
		const auto writeDepth = [&] {
			list->setRenderTarget({}, depth);
			drawSquare(first, kNear);
			list->setRenderTarget(swapChain->currentBackBuffer(), depth);
		};
		EXPECT_EQ(pixels(writeDepth, [&] { drawSquare(pipeline, kFar); }), 0u);	// hidden by it
	}
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Depth, APipelineThatOnlyWritesDepthNeedsTheSameTarget)
{
	PipelineDesc desc = depthDesc();
	desc.renderTargetFormat = Format::Unknown;
	desc.pixelShader = nullptr;
	const PipelineHandle depthOnly = device->createPipeline(desc);
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	EXPECT_EQ(pixels(depthOnly, kNear), 0u);	// a colour target is set
	EXPECT_TRUE(logged("another renderTargetFormat"));
	errors.clear();
	frame([&](TextureHandle) {
		list->setRenderTarget({}, depth);
		setUpDraw();
		drawSquare(pipeline, kNear);
	});
	EXPECT_TRUE(logged("no render target is set"));
	errors.clear();
	frame([&](TextureHandle) { list->setRenderTarget({}, {}); });
	EXPECT_TRUE(logged("Render target is a null"));
}

TEST_F(D3D12Depth, APipelineWithNeitherColourNorDepthIsAnError)
{
	PipelineDesc desc = flatDesc();
	desc.renderTargetFormat = Format::Unknown;
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	EXPECT_TRUE(logged("draws into nothing"));
}

TEST_F(D3D12Depth, WithoutTheWriteTheTestStillHides)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	PipelineDesc desc = depthDesc();
	desc.depthWrite = false;
	const PipelineHandle noWrite = device->createPipeline(desc);
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kNear); }, [&] { drawSquare(noWrite, kFar); }), 0u);
}

TEST_F(D3D12Depth, ClearDepthForgetsWhatWasDrawn)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kNear); list->clearDepth(depth); }, [&] { drawSquare(pipeline, kFar); }), wholeSquare());
}

// ---- The pipeline and the depth target must agree -----------------------------------------------

TEST_F(D3D12Depth, ADepthPipelineWithoutADepthTargetIsSkipped)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	frame([&](TextureHandle backBuffer) {
		list->setRenderTarget(backBuffer);
		setUpDraw();
		drawSquare(pipeline, kNear);
	});
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_TRUE(logged("Draw skipped"));
	EXPECT_TRUE(logged("depth"));
}

TEST_F(D3D12Depth, APipelineWithoutDepthOnADepthTargetIsSkipped)
{
	const PipelineHandle pipeline = device->createPipeline(flatDesc());
	EXPECT_EQ(pixels(pipeline, kNear), 0u);
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_TRUE(logged("Draw skipped"));
	EXPECT_TRUE(logged("depth"));
}

TEST_F(D3D12Depth, APipelineWithoutDepthDrawsWithoutADepthTarget)
{
	const PipelineHandle pipeline = device->createPipeline(flatDesc());
	frame([&](TextureHandle backBuffer) {
		list->setRenderTarget(backBuffer);
		setUpDraw();
		drawSquare(pipeline, kNear);
	});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Depth, SettingATargetWithoutDepthForgetsTheDepthTarget)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	frame([&](TextureHandle backBuffer) {
		list->setRenderTarget(backBuffer, depth);
		list->setRenderTarget(backBuffer);
		setUpDraw();
		drawSquare(pipeline, kNear);
	});
	EXPECT_EQ(errors.size(), 1u);
	EXPECT_TRUE(logged("Draw skipped"));
}

TEST_F(D3D12Depth, BeginForgetsTheDepthTarget)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	frame([&](TextureHandle backBuffer) { list->setRenderTarget(backBuffer, depth); });
	ASSERT_TRUE(errors.empty());
	frame([&](TextureHandle) {
		setUpDraw();
		drawSquare(pipeline, kNear);
	});
	EXPECT_EQ(errors.size(), 1u);
	EXPECT_TRUE(logged("Draw skipped"));
}

// ---- Wrong textures -----------------------------------------------------------------------------

TEST_F(D3D12Depth, SettingADestroyedDepthTargetIsAnError)
{
	const TextureHandle gone = createDepth();
	device->destroy(gone);
	device->waitIdle();
	frame([&](TextureHandle backBuffer) { list->setRenderTarget(backBuffer, gone); });
	EXPECT_EQ(errors.size(), 1u);
}

TEST_F(D3D12Depth, SettingAColorTextureAsDepthIsAnError)
{
	frame([&](TextureHandle backBuffer) { list->setRenderTarget(backBuffer, backBuffer); });
	EXPECT_EQ(errors.size(), 1u);
}

TEST_F(D3D12Depth, ClearDepthOfANullHandleIsAnError)
{
	frame([&](TextureHandle) { list->clearDepth(TextureHandle{}); });
	EXPECT_EQ(errors.size(), 1u);
}

TEST_F(D3D12Depth, ClearDepthOfAColorTextureIsAnError)
{
	frame([&](TextureHandle backBuffer) { list->clearDepth(backBuffer); });
	EXPECT_EQ(errors.size(), 1u);
}

// ---- The debug layer ----------------------------------------------------------------------------

TEST_F(D3D12Depth, TheDebugLayerHasNothingToSay)
{
	Microsoft::WRL::ComPtr<ID3D12InfoQueue> messages;
	if (FAILED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&messages))))
		GTEST_SKIP() << "no D3D12 debug layer";

	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	messages->ClearStoredMessages();
	for (int i = 0; i < 3; ++i)
		EXPECT_EQ(pixels(pipeline, kNear), wholeSquare());

	// Out of the DepthWrite state and back: the barriers a later use of the depth will need.
	frame([&](TextureHandle) {
		list->barrier(depth, ResourceState::DepthWrite, ResourceState::Common);
		list->barrier(depth, ResourceState::Common, ResourceState::DepthWrite);
	});
	device->waitIdle();

	for (UINT64 i = 0; i < messages->GetNumStoredMessages(); ++i) {
		SIZE_T size = 0;
		messages->GetMessage(i, nullptr, &size);
		std::vector<std::byte> bytes(size);
		auto* message = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
		ASSERT_TRUE(SUCCEEDED(messages->GetMessage(i, message, &size)));
		EXPECT_GT(message->Severity, D3D12_MESSAGE_SEVERITY_WARNING) << message->pDescription;
	}
}
