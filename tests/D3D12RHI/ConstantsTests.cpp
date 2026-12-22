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

// ADR-0018, sections 2 and 3: CommandList::setConstants, binding again when the root signature
// changes, and the check in draw. Three pipelines, of three tiers:
//
//   plain       Test.vs + Test.ps            no constants      tier 0
//   constants   Constants.vs + Test.ps       b0 (64), b2 (32)  tier 4
//   both        Constants.vs + Constants.ps  b0, b2, b5 (16)   tier 8
//
// The D3D12 debug layer checks the commands; run under a debug output viewer, these tests must
// show no D3D12 error. The windows are hidden. These tests need a GPU that runs Direct3D 12;
// without one, they are skipped.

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

	// The cbuffers of the Constants shaders, with HLSL's layout.
	struct Camera {			// b0: float4x4 viewProjection
		float viewProjection[16]{ 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1 };
	};
	struct Object {			// b2: float4 tint; float scale; packed into 32 bytes
		float tint[4]{ 0, 0, 0, 0 };
		float scale{ 1.0f };
		float padding[3]{};
	};
	struct Material {		// b5: float4 color
		float color[4]{ 1, 0.5f, 0, 1 };
	};
	static_assert(sizeof(Camera) == 64);
	static_assert(sizeof(Object) == 32);
	static_assert(sizeof(Material) == 16);

	ShaderBytecode load(std::string_view name, ShaderStage stage)
	{
		std::optional<ShaderBytecode> shader = lattice::rhi::loadShader(Backend::D3D12, name, stage);
		return shader ? std::move(*shader) : ShaderBytecode{};
	}

	class D3D12Constants : public ::testing::Test {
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

			d3d12Device = lattice::d3d12::Device::create();
			if (d3d12Device == nullptr)
				GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
			device = d3d12Device.get();
			swapChain = device->createSwapChain(*window);
			ASSERT_NE(swapChain, nullptr);
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);

			plainVertex = load("Test", ShaderStage::Vertex);
			plainPixel = load("Test", ShaderStage::Pixel);
			constantsVertex = load("Constants", ShaderStage::Vertex);
			constantsPixel = load("Constants", ShaderStage::Pixel);
			ASSERT_FALSE(plainVertex.code.empty());
			ASSERT_FALSE(constantsPixel.code.empty());

			plain = createPipeline(plainVertex, plainPixel);
			constants = createPipeline(constantsVertex, plainPixel);
			both = createPipeline(constantsVertex, constantsPixel);
			ASSERT_FALSE(plain.isNull());
			ASSERT_FALSE(constants.isNull());
			ASSERT_FALSE(both.isNull());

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
			d3d12Device.reset();

			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		PipelineHandle createPipeline(const ShaderBytecode& vertex, const ShaderBytecode& pixel)
		{
			lattice::rhi::PipelineDesc desc;
			desc.vertexShader = &vertex;
			desc.pixelShader = &pixel;
			desc.vertexAttributes = kLayout;
			desc.vertexStride = sizeof(Position);
			desc.renderTargetFormat = swapChain->format();
			desc.name = "Constants test";
			return device->createPipeline(desc);
		}

		// One whole frame: clear, set the target, viewport, scissor and vertices, then whatever
		// record() adds, then present.
		template<typename Record>
		void frame(Record record)
		{
			device->beginFrame();
			list->begin();
			const TextureHandle backBuffer = swapChain->currentBackBuffer();
			list->barrier(backBuffer, ResourceState::Present, ResourceState::RenderTarget);
			list->clearRenderTarget(backBuffer, kBlue);
			list->setRenderTarget(backBuffer);
			list->setViewport({ 0.0f, 0.0f, static_cast<float>(swapChain->width()), static_cast<float>(swapChain->height()) });
			list->setScissor({ 0, 0, swapChain->width(), swapChain->height() });
			list->setVertexBuffer(vertices);
			record();
			list->barrier(backBuffer, ResourceState::RenderTarget, ResourceState::Present);
			list->end();
			device->submit(*list);
			swapChain->present();
			device->endFrame();
		}

		// The constants of Constants.vs.hlsl.
		void setVertexConstants()
		{
			list->setConstants(0, Camera{});
			list->setConstants(2, Object{});
		}

		std::vector<std::string> errors;
		std::unique_ptr<Window> window;
		std::unique_ptr<lattice::d3d12::Device> d3d12Device;
		lattice::rhi::Device* device{ nullptr };
		std::unique_ptr<lattice::rhi::SwapChain> swapChain;
		std::unique_ptr<lattice::rhi::CommandList> list;
		ShaderBytecode plainVertex, plainPixel, constantsVertex, constantsPixel;
		PipelineHandle plain, constants, both;
		BufferHandle vertices;

	private:
		Level _previousLevel{ Level::Info };
	};
}

// ---- Drawing with constants ---------------------------------------------------------------------

TEST_F(D3D12Constants, DrawsWithItsConstants)
{
	frame([&] {
		list->setPipeline(constants);
		setVertexConstants();
		list->draw(3);
	});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Constants, ConstantsSetBeforeThePipelineAreBoundBySetPipeline)
{
	frame([&] {
		setVertexConstants();
		list->setPipeline(constants);
		list->draw(3);
	});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Constants, TheTemplateAndTheRawCallAreTheSame)
{
	const Camera camera;
	const Object object;
	frame([&] {
		list->setPipeline(constants);
		list->setConstants(0, &camera, sizeof(camera));
		list->setConstants(2, &object, sizeof(object));
		list->draw(3);
	});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Constants, ConstantsCanChangeBetweenDraws)
{
	frame([&] {
		list->setPipeline(constants);
		setVertexConstants();
		list->draw(3);
		Object bigger;
		bigger.scale = 2.0f;
		list->setConstants(2, bigger);
		list->draw(3);
	});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Constants, ConstantsStayBoundAcrossPipelinesOfOneTier)
{
	const PipelineHandle sameTier = createPipeline(constantsVertex, plainPixel);
	ASSERT_FALSE(sameTier.isNull());
	frame([&] {
		setVertexConstants();
		list->setPipeline(constants);
		list->draw(3);
		list->setPipeline(sameTier);
		list->draw(3);
	});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Constants, ConstantsAreBoundAgainWhenTheRootSignatureChanges)
{
	frame([&] {
		setVertexConstants();
		list->setConstants(5, Material{});
		list->setPipeline(plain);		// tier 0: nothing to bind
		list->draw(3);
		list->setPipeline(constants);	// tier 4: b0 and b2 bound again
		list->draw(3);
		list->setPipeline(both);		// tier 8: b0, b2 and b5
		list->draw(3);
		list->setPipeline(constants);	// back to tier 4
		list->draw(3);
	});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Constants, ConstantsAreSetFrameAfterFrame)
{
	// More frames than slots: the pages of the constants are recycled.
	for (int i = 0; i < 10; ++i) {
		frame([&] {
			list->setPipeline(both);
			setVertexConstants();
			list->setConstants(5, Material{});
			list->draw(3);
		});
	}
	EXPECT_TRUE(errors.empty());
	EXPECT_LE(d3d12Device->constants().pageCount(), lattice::rhi::kFramesInFlight + 1);
}

TEST_F(D3D12Constants, APipelineWithoutConstantsNeedsNone)
{
	frame([&] {
		list->setPipeline(plain);
		list->draw(3);
	});
	EXPECT_TRUE(errors.empty());
}

// ---- Draws that are skipped ---------------------------------------------------------------------

TEST_F(D3D12Constants, ADrawWithoutItsConstantsIsSkipped)
{
	frame([&] {
		list->setPipeline(constants);
		list->setConstants(0, Camera{});	// b2 is missing
		list->draw(3);
	});
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("b2"), std::string::npos);
}

TEST_F(D3D12Constants, ADrawWithTooFewBytesIsSkipped)
{
	frame([&] {
		list->setPipeline(constants);
		list->setConstants(0, Camera{});
		list->setConstants(2, Material{});	// 16 bytes, the shader reads 32
		list->draw(3);
	});
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("b2"), std::string::npos);
	EXPECT_NE(errors[0].find("32"), std::string::npos);
	EXPECT_NE(errors[0].find("16"), std::string::npos);
}

TEST_F(D3D12Constants, BeginForgetsTheConstantsOfTheLastFrame)
{
	frame([&] {
		list->setPipeline(constants);
		setVertexConstants();
		list->draw(3);
	});
	EXPECT_TRUE(errors.empty());

	frame([&] {
		list->setPipeline(constants);
		list->draw(3);	// last frame's constants are gone
	});
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("b0"), std::string::npos);
}

TEST_F(D3D12Constants, ADrawWithoutAPipelineIsSkipped)
{
	frame([&] { list->draw(3); });
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("no pipeline"), std::string::npos);
}

// ---- What setConstants refuses ------------------------------------------------------------------

TEST_F(D3D12Constants, ASlotPastTheLastIsLogged)
{
	frame([&] { list->setConstants(8, Material{}); });
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("b8"), std::string::npos);
}

TEST_F(D3D12Constants, NullDataIsLogged)
{
	frame([&] { list->setConstants(0, nullptr, 16); });
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("null"), std::string::npos);
}

TEST_F(D3D12Constants, ZeroBytesAreLogged)
{
	const Material material;
	frame([&] { list->setConstants(0, &material, 0); });
	EXPECT_EQ(errors.size(), 1u);
}
