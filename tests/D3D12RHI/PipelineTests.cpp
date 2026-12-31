#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "D3D12/Device.h"
#include "D3D12/Pipeline.h"
#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Shader.h"

// ADR-0016, step 5: the pipelines of the D3D12 backend. They are built from tests/Shaders/
// Test.vs.hlsl (one float3 ATTRIBUTE0 input) and Test.ps.hlsl, compiled next to lattice_d3d12rhi_tests.exe.
// These tests need a GPU that runs Direct3D 12; on a machine without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Backend;
	using lattice::rhi::Format;
	using lattice::rhi::PipelineDesc;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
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

	// The layout Test.vs.hlsl reads: one float3 ATTRIBUTE0.
	const std::array<VertexAttribute, 1> kPositionOnly{ {
		{ 0, Format::RGB32Float, 0 },
	} };

	// A D3D12 device, the two test shaders, and the Renderer errors of the test.
	class D3D12Pipeline : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));

			device = lattice::d3d12::Device::create();
			if (device == nullptr)
				GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";

			vertexShader = lattice::rhi::loadShader(Backend::D3D12, "Test", ShaderStage::Vertex);
			pixelShader = lattice::rhi::loadShader(Backend::D3D12, "Test", ShaderStage::Pixel);
			ASSERT_TRUE(vertexShader.has_value());
			ASSERT_TRUE(pixelShader.has_value());
		}

		void TearDown() override
		{
			device.reset();
			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		// A valid desc: the two test shaders, their layout, the back buffer's format.
		PipelineDesc validDesc() const
		{
			PipelineDesc desc;
			desc.vertexShader = &*vertexShader;
			desc.pixelShader = &*pixelShader;
			desc.vertexAttributes = kPositionOnly;
			desc.vertexStride = 3 * sizeof(float);
			desc.renderTargetFormat = Format::RGBA8Unorm;
			desc.name = "Test pipeline";
			return desc;
		}

		std::unique_ptr<lattice::d3d12::Device> device;
		std::optional<ShaderBytecode> vertexShader;
		std::optional<ShaderBytecode> pixelShader;
		std::vector<std::string> errors;

	private:
		Level _previousLevel{ Level::Info };
	};
}

TEST_F(D3D12Pipeline, CreateReturnsAHandleOfTheDevice)
{
	const PipelineHandle handle = device->createPipeline(validDesc());
	ASSERT_FALSE(handle.isNull());
	const lattice::d3d12::Pipeline* pipeline = device->pipeline(handle);
	ASSERT_NE(pipeline, nullptr);
	EXPECT_NE(pipeline->rootSignature, nullptr);
	EXPECT_NE(pipeline->pipelineState, nullptr);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Pipeline, DrawsAListOfTriangles)
{
	const PipelineHandle handle = device->createPipeline(validDesc());
	ASSERT_FALSE(handle.isNull());
	EXPECT_EQ(device->pipeline(handle)->topology, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

TEST_F(D3D12Pipeline, WithoutANameIsCreatedAnyway)
{
	PipelineDesc desc = validDesc();
	desc.name = {};
	EXPECT_FALSE(device->createPipeline(desc).isNull());
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Pipeline, WithoutAVertexShaderIsAnError)
{
	PipelineDesc desc = validDesc();
	desc.vertexShader = nullptr;
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Test pipeline"), std::string::npos);
}

TEST_F(D3D12Pipeline, WithoutAPixelShaderIsAnError)
{
	PipelineDesc desc = validDesc();
	desc.pixelShader = nullptr;
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	EXPECT_EQ(errors.size(), 1u);
}

TEST_F(D3D12Pipeline, ShadersSwappedAreAnError)
{
	PipelineDesc desc = validDesc();
	desc.vertexShader = &*pixelShader;
	desc.pixelShader = &*vertexShader;
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	EXPECT_EQ(errors.size(), 1u);
}

TEST_F(D3D12Pipeline, AnUnknownRenderTargetFormatIsAnError)
{
	PipelineDesc desc = validDesc();
	desc.renderTargetFormat = Format::Unknown;
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	EXPECT_EQ(errors.size(), 1u);
}

TEST_F(D3D12Pipeline, ALayoutMissingAShaderInputIsAnError)
{
	// Test.vs.hlsl reads ATTRIBUTE0: an empty layout gives it nothing to read. The driver refuses
	// the pipeline state.
	PipelineDesc desc = validDesc();
	desc.vertexAttributes = {};
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("pipeline state"), std::string::npos);
}

TEST_F(D3D12Pipeline, AWrongLocationIsAnError)
{
	PipelineDesc desc = validDesc();
	const std::array<VertexAttribute, 2> twice{ { { 0, Format::RGB32Float, 0 }, { 0, Format::RG32Float, 12 } } };
	desc.vertexAttributes = twice;
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	const std::array<VertexAttribute, 2> tooHigh{ { { 0, Format::RGB32Float, 0 }, { 16, Format::RG32Float, 12 } } };
	desc.vertexAttributes = tooHigh;
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	ASSERT_EQ(errors.size(), 2u);
	EXPECT_NE(errors[0].find("two vertex attributes have location 0"), std::string::npos) << errors[0];
	EXPECT_NE(errors[1].find("location 16, the last one is 15"), std::string::npos) << errors[1];
}

TEST_F(D3D12Pipeline, TheOrderOfTheAttributesDoesNotMatter)
{
	// They are found by their location. An attribute the shader does not read is allowed.
	PipelineDesc desc = validDesc();
	const std::array<VertexAttribute, 2> layout{ { { 1, Format::RG32Float, 12 }, { 0, Format::RGB32Float, 0 } } };
	desc.vertexAttributes = layout;
	desc.vertexStride = 20;
	EXPECT_FALSE(device->createPipeline(desc).isNull());
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Pipeline, TwoPipelinesHaveTwoHandles)
{
	const PipelineHandle a = device->createPipeline(validDesc());
	const PipelineHandle b = device->createPipeline(validDesc());
	EXPECT_FALSE(a == b);
	EXPECT_NE(device->pipeline(a), device->pipeline(b));
}

TEST_F(D3D12Pipeline, DestroyIgnoresANullHandle)
{
	device->destroy(PipelineHandle{});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Pipeline, DestroyedPipelinesAreGoneAfterWaitIdle)
{
	const PipelineHandle handle = device->createPipeline(validDesc());
	ASSERT_FALSE(handle.isNull());
	device->destroy(handle);
	device->waitIdle();
	EXPECT_EQ(device->pipeline(handle), nullptr);
}

TEST_F(D3D12Pipeline, DestroyKeepsThePipelineUntilTheGpuIsDone)
{
	const PipelineHandle handle = device->createPipeline(validDesc());
	ASSERT_FALSE(handle.isNull());
	device->destroy(handle);
	EXPECT_NE(device->pipeline(handle), nullptr);
}

TEST_F(D3D12Pipeline, FramesReleaseDestroyedPipelines)
{
	const PipelineHandle handle = device->createPipeline(validDesc());
	ASSERT_FALSE(handle.isNull());

	device->beginFrame();
	device->destroy(handle);
	device->endFrame();
	EXPECT_NE(device->pipeline(handle), nullptr);

	for (std::uint32_t frame = 0; frame < lattice::rhi::kFramesInFlight; ++frame) {
		device->beginFrame();
		device->endFrame();
	}
	device->beginFrame();
	EXPECT_EQ(device->pipeline(handle), nullptr);
	device->endFrame();
}

TEST_F(D3D12Pipeline, BuffersAndPipelinesAreReleasedTogether)
{
	lattice::rhi::BufferDesc bufferDesc;
	const float vertex[3]{ 0.0f, 0.0f, 0.0f };
	bufferDesc.size = sizeof(vertex);
	bufferDesc.stride = sizeof(vertex);
	bufferDesc.initialData = vertex;
	const lattice::rhi::BufferHandle buffer = device->createBuffer(bufferDesc);
	const PipelineHandle pipeline = device->createPipeline(validDesc());
	ASSERT_FALSE(buffer.isNull());
	ASSERT_FALSE(pipeline.isNull());

	device->destroy(buffer);
	device->destroy(pipeline);
	device->waitIdle();
	EXPECT_EQ(device->buffer(buffer), nullptr);
	EXPECT_EQ(device->pipeline(pipeline), nullptr);
}
