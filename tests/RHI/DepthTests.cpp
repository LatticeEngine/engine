#include <gtest/gtest.h>

#include <array>
#include <cstddef>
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
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/SwapChain.h"
#include "RHI/Texture.h"
#include "Support/DeviceTest.h"

// ADR-0019, step 4: depth and culling in the pipelines and the command list.
//
//   list.setRenderTarget(backBuffer, depth)
//   list.clearDepth(depth)
//   list.setPipeline(pipeline)            depthFormat, depthTest, depthWrite, cullMode
//
// The image is read back to count the pixels a draw really writes: enough to see what is culled and
// what is hidden.

namespace {
	using lattice::tests::SwapChainTest;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::CullMode;
	using lattice::rhi::Format;
	using lattice::rhi::PipelineDesc;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::TextureDesc;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::VertexAttribute;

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

	const std::array<VertexAttribute, 1> kLayout{ { { 0, Format::RGB32Float, 0 } } };
	const lattice::math::Vec4 kBlue{ 0.1f, 0.2f, 0.6f, 1.0f };

	// A device, a hidden window and its swap chain, a depth target of its size, a command list,
	// the squares, and the Renderer errors of the test.
	class GpuDepth : public SwapChainTest {
	protected:
		GpuDepth() { errorsAreFailures = false; }

		void SetUp() override
		{
			SwapChainTest::SetUp();
			if (swapChain == nullptr)
				return;
			vertexShader = lattice::rhi::loadShader(backend(), "Test", ShaderStage::Vertex);
			pixelShader = lattice::rhi::loadShader(backend(), "Test", ShaderStage::Pixel);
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
		// starts with a cleared depth target. The colours are cleared again between the two: what is
		// not blue at the end was written by counted().
		template<typename Before, typename Counted>
		std::uint64_t pixels(Before before, Counted counted)
		{
			ReadbackHandle readback;
			frame([&](TextureHandle backBuffer) {
				list->setRenderTarget(backBuffer, depth);
				list->clearDepth(depth);
				setUpDraw();
				before();
				list->clearRenderTarget(backBuffer, kBlue);
				counted();
				list->barrier(backBuffer, ResourceState::RenderTarget, ResourceState::CopySource);
				readback = list->readTexture(backBuffer);
				list->barrier(backBuffer, ResourceState::CopySource, ResourceState::RenderTarget);
			});
			device->waitIdle();
			const std::optional<ReadbackData> data = device->takeReadback(readback);
			if (!data) {
				ADD_FAILURE() << "could not read the image";
				return 0;
			}
			// The shader draws a colour without green, blue has some. The green is second in every format.
			std::uint64_t count = 0;
			for (std::size_t i = 1; i < data->pixels.size(); i += 4)
				count += data->pixels[i] == std::byte{ 0 };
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

		std::optional<ShaderBytecode> vertexShader;
		std::optional<ShaderBytecode> pixelShader;
		BufferHandle vertices;
		TextureHandle depth;

	private:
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

TEST_P(GpuDepth, APipelineCanUseADepthTargetOrNot)
{
	EXPECT_FALSE(device->createPipeline(depthDesc()).isNull());
	EXPECT_FALSE(device->createPipeline(flatDesc()).isNull());
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuDepth, WritingDepthWithoutTestingItIsAnError)
{
	PipelineDesc desc = depthDesc();
	desc.depthTest = false;
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Test pipeline"), std::string::npos);
}

TEST_P(GpuDepth, TheDepthStatesAreIgnoredWithoutADepthFormat)
{
	PipelineDesc desc = flatDesc();
	desc.depthTest = false;		// with depthWrite: an error if there was a depth target
	EXPECT_FALSE(device->createPipeline(desc).isNull());
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuDepth, ADepthFormatThatIsNotOneIsAnError)
{
	PipelineDesc desc = depthDesc();
	desc.depthFormat = Format::RGBA8Unorm;
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Test pipeline"), std::string::npos);
}

// ---- Culling ------------------------------------------------------------------------------------

TEST_P(GpuDepth, CullBackHidesCounterClockwiseTriangles)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());	// Back is the default
	EXPECT_EQ(pixels(pipeline, kNear), wholeSquare());
	EXPECT_EQ(pixels(pipeline, kNearBack), 0u);
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuDepth, CullFrontHidesClockwiseTriangles)
{
	PipelineDesc desc = depthDesc();
	desc.cullMode = CullMode::Front;
	const PipelineHandle pipeline = device->createPipeline(desc);
	EXPECT_EQ(pixels(pipeline, kNear), 0u);
	EXPECT_EQ(pixels(pipeline, kNearBack), wholeSquare());
}

TEST_P(GpuDepth, CullNoneHidesNothing)
{
	PipelineDesc desc = depthDesc();
	desc.cullMode = CullMode::None;
	const PipelineHandle pipeline = device->createPipeline(desc);
	EXPECT_EQ(pixels(pipeline, kNear), wholeSquare());
	EXPECT_EQ(pixels(pipeline, kNearBack), wholeSquare());
}

// ---- The depth test -----------------------------------------------------------------------------

TEST_P(GpuDepth, WhatIsBehindIsHidden)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kNear); }, [&] { drawSquare(pipeline, kFar); }), 0u);
}

TEST_P(GpuDepth, WhatIsInFrontIsDrawn)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kFar); }, [&] { drawSquare(pipeline, kNear); }), wholeSquare());
}

TEST_P(GpuDepth, WithoutTheTestWhatIsBehindIsDrawn)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	PipelineDesc desc = depthDesc();
	desc.depthTest = false;
	desc.depthWrite = false;
	const PipelineHandle noTest = device->createPipeline(desc);
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kNear); }, [&] { drawSquare(noTest, kFar); }), wholeSquare());
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuDepth, WithoutTheWriteNothingIsHiddenLater)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	PipelineDesc desc = depthDesc();
	desc.depthWrite = false;
	const PipelineHandle noWrite = device->createPipeline(desc);
	EXPECT_EQ(pixels([&] { drawSquare(noWrite, kNear); }, [&] { drawSquare(pipeline, kFar); }), wholeSquare());
}

// ---- Depth first, then the colours (ADR-0023) ----------------------------------------------------

TEST_P(GpuDepth, EqualOnlyKeepsTheSameDepth)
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

TEST_P(GpuDepth, AlwaysReplacesTheDepth)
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

TEST_P(GpuDepth, APassCanOnlyWriteDepth)
{
	allowMessage("writes of an unbound Render Target View are discarded");	// the colour of the first pipeline
	allowMessage("this write is unused");									// the same, said by Vulkan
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

TEST_P(GpuDepth, APipelineThatOnlyWritesDepthNeedsTheSameTarget)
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

TEST_P(GpuDepth, APipelineWithNeitherColourNorDepthIsAnError)
{
	PipelineDesc desc = flatDesc();
	desc.renderTargetFormat = Format::Unknown;
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	EXPECT_TRUE(logged("draws into nothing"));
}

TEST_P(GpuDepth, WithoutTheWriteTheTestStillHides)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	PipelineDesc desc = depthDesc();
	desc.depthWrite = false;
	const PipelineHandle noWrite = device->createPipeline(desc);
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kNear); }, [&] { drawSquare(noWrite, kFar); }), 0u);
}

TEST_P(GpuDepth, ClearDepthForgetsWhatWasDrawn)
{
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	EXPECT_EQ(pixels([&] { drawSquare(pipeline, kNear); list->clearDepth(depth); }, [&] { drawSquare(pipeline, kFar); }), wholeSquare());
}

// ---- The pipeline and the depth target must agree -----------------------------------------------

TEST_P(GpuDepth, ADepthPipelineWithoutADepthTargetIsSkipped)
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

TEST_P(GpuDepth, APipelineWithoutDepthOnADepthTargetIsSkipped)
{
	const PipelineHandle pipeline = device->createPipeline(flatDesc());
	EXPECT_EQ(pixels(pipeline, kNear), 0u);
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_TRUE(logged("Draw skipped"));
	EXPECT_TRUE(logged("depth"));
}

TEST_P(GpuDepth, APipelineWithoutDepthDrawsWithoutADepthTarget)
{
	const PipelineHandle pipeline = device->createPipeline(flatDesc());
	frame([&](TextureHandle backBuffer) {
		list->setRenderTarget(backBuffer);
		setUpDraw();
		drawSquare(pipeline, kNear);
	});
	EXPECT_TRUE(errors.empty());
}

TEST_P(GpuDepth, SettingATargetWithoutDepthForgetsTheDepthTarget)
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

TEST_P(GpuDepth, BeginForgetsTheDepthTarget)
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

TEST_P(GpuDepth, SettingADestroyedDepthTargetIsAnError)
{
	const TextureHandle gone = createDepth();
	device->destroy(gone);
	device->waitIdle();
	frame([&](TextureHandle backBuffer) { list->setRenderTarget(backBuffer, gone); });
	EXPECT_EQ(errors.size(), 1u);
}

TEST_P(GpuDepth, SettingAColorTextureAsDepthIsAnError)
{
	frame([&](TextureHandle backBuffer) { list->setRenderTarget(backBuffer, backBuffer); });
	EXPECT_EQ(errors.size(), 1u);
}

TEST_P(GpuDepth, ClearDepthOfANullHandleIsAnError)
{
	frame([&](TextureHandle) { list->clearDepth(TextureHandle{}); });
	EXPECT_EQ(errors.size(), 1u);
}

TEST_P(GpuDepth, ClearDepthOfAColorTextureIsAnError)
{
	frame([&](TextureHandle backBuffer) { list->clearDepth(backBuffer); });
	EXPECT_EQ(errors.size(), 1u);
}

// ---- The validation layer -----------------------------------------------------------------------

TEST_P(GpuDepth, TheValidationLayerHasNothingToSay)
{
	// DeviceTest::TearDown() fails on its messages.
	const PipelineHandle pipeline = device->createPipeline(depthDesc());
	for (int i = 0; i < 3; ++i)
		EXPECT_EQ(pixels(pipeline, kNear), wholeSquare());

	// Out of the DepthWrite state and back: the barriers a later use of the depth will need.
	frame([&](TextureHandle) {
		list->barrier(depth, ResourceState::DepthWrite, ResourceState::ShaderRead);
		list->barrier(depth, ResourceState::ShaderRead, ResourceState::DepthWrite);
	});
	device->waitIdle();
}

LATTICE_TEST_ON_EACH_BACKEND(GpuDepth);
