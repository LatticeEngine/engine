#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
#include "D3D12/Pipeline.h"
#include "Logging/Logger.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Shader.h"

// ADR-0022, step 2: compute pipelines, and the buffers of the graphics ones. The compute shader is
// tests/Shaders/Storage.cs.hlsl: a cbuffer at b0, a buffer at t1, a storage buffer at u0 and a storage
// texture at u1. These tests need a GPU that runs Direct3D 12; without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::d3d12::ComputePipeline;
	using lattice::d3d12::Pipeline;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Backend;
	using lattice::rhi::ComputePipelineDesc;
	using lattice::rhi::ComputePipelineHandle;
	using lattice::rhi::Format;
	using lattice::rhi::PipelineDesc;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::ShaderBinding;
	using lattice::rhi::ShaderBindingKind;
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

	const std::array<VertexAttribute, 1> kPositionOnly{ {
		{ "POSITION", Format::RGB32Float, 0 },
	} };

	ShaderBytecode load(std::string_view name, ShaderStage stage)
	{
		std::optional<ShaderBytecode> shader = lattice::rhi::loadShader(Backend::D3D12, name, stage);
		return shader ? std::move(*shader) : ShaderBytecode{};
	}

	class D3D12ComputePipeline : public ::testing::Test {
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

			compute = load("Storage", ShaderStage::Compute);
			vertex = load("Test", ShaderStage::Vertex);
			pixel = load("Test", ShaderStage::Pixel);
			ASSERT_FALSE(compute.code.empty());
			ASSERT_FALSE(vertex.code.empty());
			ASSERT_FALSE(pixel.code.empty());
		}

		void TearDown() override
		{
			device.reset();
			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		ComputePipelineHandle create(const ShaderBytecode& shader)
		{
			ComputePipelineDesc desc;
			desc.computeShader = &shader;
			desc.name = "Compute test";
			return device->createComputePipeline(desc);
		}

		// A graphics pipeline with these bindings. The test shaders use none: a root signature may have
		// more than they need.
		PipelineHandle createGraphics(std::vector<ShaderBinding> vertexBindings, std::vector<ShaderBinding> pixelBindings)
		{
			vertex.bindings = std::move(vertexBindings);
			pixel.bindings = std::move(pixelBindings);
			PipelineDesc desc;
			desc.vertexShader = &vertex;
			desc.pixelShader = &pixel;
			desc.vertexAttributes = kPositionOnly;
			desc.vertexStride = 3 * sizeof(float);
			desc.renderTargetFormat = Format::RGBA8Unorm;
			desc.name = "Graphics test";
			return device->createPipeline(desc);
		}

		void expectError(std::string_view text)
		{
			Logger::getInstance().flush();
			ASSERT_EQ(errors.size(), 1u);
			EXPECT_NE(errors.front().find(text), std::string::npos) << errors.front();
			errors.clear();
		}
		void expectNoError()
		{
			Logger::getInstance().flush();
			for (const std::string& error : errors)
				ADD_FAILURE() << error;
		}

		std::unique_ptr<lattice::d3d12::Device> device;
		ShaderBytecode compute, vertex, pixel;
		std::vector<std::string> errors;
	private:
		Level _previousLevel{ Level::Info };
	};
}

TEST_F(D3D12ComputePipeline, KnowsWhatItsShaderUses)
{
	const ComputePipeline* pipeline = device->computePipeline(create(compute));
	ASSERT_NE(pipeline, nullptr);
	EXPECT_NE(pipeline->pipelineState, nullptr);
	EXPECT_EQ(pipeline->constantSizes[0], 16u);
	EXPECT_EQ(pipeline->buffersRead, 0b10u);
	EXPECT_EQ(pipeline->bufferStrides[1], 32u);
	EXPECT_EQ(pipeline->texturesRead, 0u);
	EXPECT_EQ(pipeline->samplersRead, 0u);
	EXPECT_EQ(pipeline->storageBuffersUsed, 0b01u);
	EXPECT_EQ(pipeline->storageStrides[0], 4u);
	EXPECT_EQ(pipeline->storageTexturesUsed, 0b10u);
	expectNoError();
}

TEST_F(D3D12ComputePipeline, ItsTablesFollowEachOther)
{
	const ComputePipeline* pipeline = device->computePipeline(create(compute));
	ASSERT_NE(pipeline, nullptr);
	EXPECT_EQ(pipeline->constantSlots, 1u);
	EXPECT_EQ(pipeline->textureSlots, 2u);
	EXPECT_EQ(pipeline->samplerSlots, 0u);
	EXPECT_EQ(pipeline->storageSlots, 2u);
	EXPECT_EQ(pipeline->textureParameter(), 1u);
	EXPECT_EQ(pipeline->storageParameter(), 2u);	// no samplers: right after the textures

	compute.bindings.push_back({ ShaderBindingKind::Sampler, 2, 0 });
	compute.bindings.push_back({ ShaderBindingKind::StorageBuffer, 4, 16 });
	pipeline = device->computePipeline(create(compute));
	ASSERT_NE(pipeline, nullptr);
	EXPECT_EQ(pipeline->samplerSlots, 4u);
	EXPECT_EQ(pipeline->storageSlots, 8u);
	EXPECT_EQ(pipeline->samplerParameter(), 2u);
	EXPECT_EQ(pipeline->storageParameter(), 3u);
	expectNoError();
}

TEST_F(D3D12ComputePipeline, AWrongShaderIsRefused)
{
	EXPECT_TRUE(device->createComputePipeline({}).isNull());
	expectError("it needs a compute shader");
	EXPECT_TRUE(create(pixel).isNull());
	expectError("it needs a compute shader");
}

TEST_F(D3D12ComputePipeline, AWrongBytecodeIsRefused)
{
	compute.code.resize(compute.code.size() / 2);
	EXPECT_TRUE(create(compute).isNull());
	expectError("Could not create the pipeline state of compute pipeline \"Compute test\"");
}

TEST_F(D3D12ComputePipeline, AStorageSlotPastTheLastIsRefused)
{
	compute.bindings.push_back({ ShaderBindingKind::StorageBuffer, 8, 4 });
	EXPECT_TRUE(create(compute).isNull());
	expectError("compute shader reads slot u8, the last slot is u7");
}

TEST_F(D3D12ComputePipeline, TheRootSignatureIsSharedButNotWithDraws)
{
	// A pointer into the pool is only valid until the next add: keep the root signature at once.
	const ComputePipelineHandle first = create(compute);
	const ComputePipelineHandle second = create(compute);
	ASSERT_FALSE(first.isNull());
	ASSERT_FALSE(second.isNull());
	ID3D12RootSignature* shared = device->computePipeline(first)->rootSignature.Get();
	EXPECT_EQ(device->computePipeline(second)->rootSignature.Get(), shared);

	// The same tiers for a draw, except u: not the same kind either way.
	compute.bindings = { { ShaderBindingKind::Buffer, 1, 32 } };
	const PipelineHandle graphics = createGraphics(compute.bindings, {});
	ASSERT_FALSE(graphics.isNull());
	EXPECT_NE(device->pipeline(graphics)->rootSignature.Get(), shared);
	expectNoError();
}

TEST_F(D3D12ComputePipeline, ADestroyedPipelineWaitsForTheGpu)
{
	const ComputePipelineHandle handle = create(compute);
	ASSERT_FALSE(handle.isNull());
	device->destroy(handle);
	EXPECT_NE(device->computePipeline(handle), nullptr);
	device->waitIdle();
	EXPECT_EQ(device->computePipeline(handle), nullptr);
	device->destroy(ComputePipelineHandle{});
	expectNoError();
}

// --- Buffers in graphics pipelines ---

TEST_F(D3D12ComputePipeline, ADrawCanReadBuffersNextToTextures)
{
	const PipelineHandle handle = createGraphics({ { ShaderBindingKind::Buffer, 0, 64 }, { ShaderBindingKind::Texture, 1, 0 } },
		{ { ShaderBindingKind::Buffer, 0, 64 }, { ShaderBindingKind::Buffer, 5, 16 } });
	ASSERT_FALSE(handle.isNull());
	const Pipeline* pipeline = device->pipeline(handle);
	EXPECT_EQ(pipeline->texturesRead, 0b10u);
	EXPECT_EQ(pipeline->buffersRead, 0b100001u);
	EXPECT_EQ(pipeline->bufferStrides[0], 64u);
	EXPECT_EQ(pipeline->bufferStrides[5], 16u);
	EXPECT_EQ(pipeline->textureSlots, 8u);
	EXPECT_EQ(pipeline->storageSlots, 0u);
	EXPECT_EQ(pipeline->constantSlots, 0u);
	expectNoError();
}

TEST_F(D3D12ComputePipeline, TwoShadersMustAgreeOnABuffer)
{
	EXPECT_TRUE(createGraphics({ { ShaderBindingKind::Buffer, 3, 64 } }, { { ShaderBindingKind::Buffer, 3, 16 } }).isNull());
	expectError("slot t3 is read as 64 bytes by one shader and 16 bytes by the other");
	EXPECT_TRUE(createGraphics({ { ShaderBindingKind::Buffer, 3, 64 } }, { { ShaderBindingKind::Texture, 3, 0 } }).isNull());
	expectError("slot t3 is a texture for one shader and a buffer for the other");
}

TEST_F(D3D12ComputePipeline, ADrawCannotWriteToAResource)
{
	EXPECT_TRUE(createGraphics({}, { { ShaderBindingKind::StorageBuffer, 2, 4 } }).isNull());
	expectError("it uses u2, only a compute shader can write");
	EXPECT_TRUE(createGraphics({}, { { ShaderBindingKind::StorageTexture, 0, 0 } }).isNull());
	expectError("it uses u0, only a compute shader can write");
}

TEST_F(D3D12ComputePipeline, TheDebugLayerHasNothingToSay)
{
	Microsoft::WRL::ComPtr<ID3D12InfoQueue> messages;
	if (FAILED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&messages))))
		GTEST_SKIP() << "no D3D12 debug layer";

	messages->ClearStoredMessages();
	device->destroy(create(compute));
	compute.bindings.push_back({ ShaderBindingKind::Sampler, 7, 0 });
	compute.bindings.push_back({ ShaderBindingKind::Texture, 15, 0 });
	compute.bindings.push_back({ ShaderBindingKind::ConstantBuffer, 7, 16 });
	compute.bindings.push_back({ ShaderBindingKind::StorageBuffer, 7, 4 });
	EXPECT_FALSE(create(compute).isNull());	// the largest root signature
	device->waitIdle();

	for (UINT64 i = 0; i < messages->GetNumStoredMessages(); ++i) {
		SIZE_T length = 0;
		messages->GetMessage(i, nullptr, &length);
		std::vector<std::byte> storage(length);
		D3D12_MESSAGE* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
		messages->GetMessage(i, message, &length);
		if (message->Severity <= D3D12_MESSAGE_SEVERITY_WARNING)
			ADD_FAILURE() << message->pDescription;
	}
	expectNoError();
}
