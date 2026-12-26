#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "D3D12/Device.h"
#include "D3D12/Pipeline.h"
#include "Logging/Logger.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Shader.h"

// ADR-0018, section 3: each pipeline gets the root signature of the tier its constant buffers
// need (0, 1, 2, 4 or 8 root CBVs), from a cache shared by the device's pipelines. The shaders are
// tests/Shaders/Test.*.hlsl (no constants) and Constants.*.hlsl (b0 and b2; b0 and b5). These
// tests need a GPU that runs Direct3D 12; without one, they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Backend;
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

	// The layout the test vertex shaders read: one float3 POSITION.
	const std::array<VertexAttribute, 1> kPositionOnly{ {
		{ "POSITION", Format::RGB32Float, 0 },
	} };

	ShaderBytecode load(std::string_view name, ShaderStage stage)
	{
		std::optional<ShaderBytecode> shader = lattice::rhi::loadShader(Backend::D3D12, name, stage);
		return shader ? std::move(*shader) : ShaderBytecode{};
	}

	// A D3D12 device, the test shaders, and the Renderer errors of the test.
	class D3D12RootSignature : public ::testing::Test {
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

			plainVertex = load("Test", ShaderStage::Vertex);
			plainPixel = load("Test", ShaderStage::Pixel);
			constantsVertex = load("Constants", ShaderStage::Vertex);
			constantsPixel = load("Constants", ShaderStage::Pixel);
			ASSERT_FALSE(plainVertex.code.empty());
			ASSERT_FALSE(plainPixel.code.empty());
			ASSERT_FALSE(constantsVertex.code.empty());
			ASSERT_FALSE(constantsPixel.code.empty());
		}

		void TearDown() override
		{
			device.reset();
			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		PipelineDesc desc(const ShaderBytecode& vertex, const ShaderBytecode& pixel) const
		{
			PipelineDesc d;
			d.vertexShader = &vertex;
			d.pixelShader = &pixel;
			d.vertexAttributes = kPositionOnly;
			d.vertexStride = 3 * sizeof(float);
			d.renderTargetFormat = Format::RGBA8Unorm;
			d.name = "Root signature test";
			return d;
		}

		const lattice::d3d12::Pipeline* create(const ShaderBytecode& vertex, const ShaderBytecode& pixel)
		{
			const PipelineHandle handle = device->createPipeline(desc(vertex, pixel));
			return handle.isNull() ? nullptr : device->pipeline(handle);
		}

		std::unique_ptr<lattice::d3d12::Device> device;
		ShaderBytecode plainVertex, plainPixel, constantsVertex, constantsPixel;
		std::vector<std::string> errors;

	private:
		Level _previousLevel{ Level::Info };
	};
}

// --- Tiers ---

TEST_F(D3D12RootSignature, ShadersWithoutConstantsGetTier0)
{
	const lattice::d3d12::Pipeline* pipeline = create(plainVertex, plainPixel);
	ASSERT_NE(pipeline, nullptr);
	EXPECT_EQ(pipeline->constantSlots, 0u);
	for (const std::uint32_t size : pipeline->constantSizes)
		EXPECT_EQ(size, 0u);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12RootSignature, TheHighestSlotPicksTheTier)
{
	// Constants.vs reads b0 and b2: three slots, rounded up to four.
	const lattice::d3d12::Pipeline* pipeline = create(constantsVertex, plainPixel);
	ASSERT_NE(pipeline, nullptr);
	EXPECT_EQ(pipeline->constantSlots, 4u);
	EXPECT_EQ(pipeline->constantSizes[0], 64u);
	EXPECT_EQ(pipeline->constantSizes[1], 0u);
	EXPECT_EQ(pipeline->constantSizes[2], 32u);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12RootSignature, BothStagesAddTheirSlots)
{
	// b0 and b2 from the vertex shader, b0 again and b5 from the pixel shader: tier 8.
	const lattice::d3d12::Pipeline* pipeline = create(constantsVertex, constantsPixel);
	ASSERT_NE(pipeline, nullptr);
	EXPECT_EQ(pipeline->constantSlots, 8u);
	EXPECT_EQ(pipeline->constantSizes[0], 64u);
	EXPECT_EQ(pipeline->constantSizes[2], 32u);
	EXPECT_EQ(pipeline->constantSizes[5], 16u);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12RootSignature, EveryTierRoundsUp)
{
	// The bindings are added by hand to a shader without constants: a root signature may have
	// parameters the shader does not read.
	struct Case { std::uint8_t highestSlot; std::uint32_t tier; };
	const std::array<Case, 8> cases{ { {0, 1}, {1, 2}, {2, 4}, {3, 4}, {4, 8}, {5, 8}, {6, 8}, {7, 8} } };
	for (const Case& c : cases) {
		ShaderBytecode vertex = plainVertex;
		vertex.bindings = { ShaderBinding{ ShaderBindingKind::ConstantBuffer, c.highestSlot, 16 } };
		const lattice::d3d12::Pipeline* pipeline = create(vertex, plainPixel);
		ASSERT_NE(pipeline, nullptr) << "highest slot b" << int(c.highestSlot);
		EXPECT_EQ(pipeline->constantSlots, c.tier) << "highest slot b" << int(c.highestSlot);
	}
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12RootSignature, TexturesAndSamplersHaveTheirOwnTiers)
{
	struct Case { std::uint8_t highestSlot; std::uint32_t tier; };
	const std::array<Case, 8> cases{ { {0, 1}, {1, 2}, {2, 4}, {4, 8}, {8, 16}, {15, 16}, {16, 24}, {23, 24} } };
	for (const Case& c : cases) {
		SCOPED_TRACE(int(c.highestSlot));
		ShaderBytecode pixel = plainPixel;
		pixel.bindings = { ShaderBinding{ ShaderBindingKind::Texture, c.highestSlot, 0 } };
		if (c.highestSlot < 8)
			pixel.bindings.push_back({ ShaderBindingKind::Sampler, c.highestSlot, 0 });
		const lattice::d3d12::Pipeline* pipeline = create(constantsVertex, pixel);
		ASSERT_NE(pipeline, nullptr);
		EXPECT_EQ(pipeline->constantSlots, 4u);
		EXPECT_EQ(pipeline->textureSlots, c.tier);
		EXPECT_EQ(pipeline->samplerSlots, c.highestSlot < 8 ? c.tier : 0u);
		EXPECT_EQ(pipeline->texturesRead, 1u << c.highestSlot);
		EXPECT_EQ(pipeline->textureParameter(), 4u);	// after the constants
		EXPECT_EQ(pipeline->samplerParameter(), 5u);
	}
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12RootSignature, BothStagesAddTheirTextures)
{
	ShaderBytecode vertex = plainVertex;
	ShaderBytecode pixel = plainPixel;
	vertex.bindings = { ShaderBinding{ ShaderBindingKind::Texture, 0, 0 }, ShaderBinding{ ShaderBindingKind::Texture, 2, 0 } };
	pixel.bindings = { ShaderBinding{ ShaderBindingKind::Texture, 2, 0 }, ShaderBinding{ ShaderBindingKind::Texture, 3, 0 } };
	const lattice::d3d12::Pipeline* pipeline = create(vertex, pixel);
	ASSERT_NE(pipeline, nullptr);
	EXPECT_EQ(pipeline->texturesRead, 0b1101u);
	EXPECT_EQ(pipeline->textureSlots, 4u);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12RootSignature, ACubeForOneShaderAndNotForTheOtherIsRefused)
{
	ShaderBytecode vertex = plainVertex;
	ShaderBytecode pixel = plainPixel;
	vertex.bindings = { ShaderBinding{ ShaderBindingKind::TextureCube, 2, 0 } };
	pixel.bindings = { ShaderBinding{ ShaderBindingKind::TextureCube, 2, 0 }, ShaderBinding{ ShaderBindingKind::Texture, 3, 0 } };
	const lattice::d3d12::Pipeline* pipeline = create(vertex, pixel);
	ASSERT_NE(pipeline, nullptr);
	EXPECT_EQ(pipeline->texturesRead, 0b1100u);
	EXPECT_EQ(pipeline->cubesRead, 0b0100u);
	EXPECT_TRUE(errors.empty());

	pixel.bindings = { ShaderBinding{ ShaderBindingKind::Texture, 2, 0 } };
	EXPECT_EQ(create(vertex, pixel), nullptr);
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("slot t2 is a cube for one shader and a flat texture for the other"), std::string::npos) << errors[0];
}

TEST_F(D3D12RootSignature, ATextureOrSamplerSlotPastTheLastIsRefused)
{
	ShaderBytecode pixel = plainPixel;
	pixel.bindings = { ShaderBinding{ ShaderBindingKind::Texture, 24, 0 } };
	EXPECT_EQ(create(plainVertex, pixel), nullptr);
	pixel.bindings = { ShaderBinding{ ShaderBindingKind::Sampler, 8, 0 } };
	EXPECT_EQ(create(plainVertex, pixel), nullptr);
	ASSERT_EQ(errors.size(), 2u);
	EXPECT_NE(errors[0].find("t24"), std::string::npos) << errors[0];
	EXPECT_NE(errors[1].find("s8"), std::string::npos) << errors[1];
}

// --- The cache ---

TEST_F(D3D12RootSignature, PipelinesOfOneTierShareTheirRootSignature)
{
	// A pointer into the pool is only valid until the next add: keep the root signature at once.
	const lattice::d3d12::Pipeline* a = create(plainVertex, plainPixel);
	ASSERT_NE(a, nullptr);
	ID3D12RootSignature* first = a->rootSignature.Get();
	const lattice::d3d12::Pipeline* b = create(plainVertex, plainPixel);
	ASSERT_NE(b, nullptr);
	EXPECT_EQ(b->rootSignature.Get(), first);
}

TEST_F(D3D12RootSignature, PipelinesOfDifferentTiersDoNot)
{
	const lattice::d3d12::Pipeline* plain = create(plainVertex, plainPixel);
	ASSERT_NE(plain, nullptr);
	ID3D12RootSignature* tier0 = plain->rootSignature.Get();
	const lattice::d3d12::Pipeline* constants = create(constantsVertex, plainPixel);
	ASSERT_NE(constants, nullptr);
	EXPECT_NE(constants->rootSignature.Get(), tier0);
}

TEST_F(D3D12RootSignature, TheRootSignatureOutlivesThePipelinesThatUsedIt)
{
	const PipelineHandle first = device->createPipeline(desc(constantsVertex, plainPixel));
	ASSERT_FALSE(first.isNull());
	ID3D12RootSignature* shared = device->pipeline(first)->rootSignature.Get();
	device->destroy(first);
	device->waitIdle();	// the pipeline is released

	const lattice::d3d12::Pipeline* second = create(constantsVertex, plainPixel);
	ASSERT_NE(second, nullptr);
	EXPECT_EQ(second->rootSignature.Get(), shared);	// still in the cache
	EXPECT_TRUE(errors.empty());
}

// --- What is refused ---

TEST_F(D3D12RootSignature, TwoSizesForOneSlotAreRefused)
{
	ShaderBytecode pixel = plainPixel;
	pixel.bindings = { ShaderBinding{ ShaderBindingKind::ConstantBuffer, 0, 16 } };	// the vertex shader reads 64
	EXPECT_EQ(create(constantsVertex, pixel), nullptr);
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("b0"), std::string::npos);
	EXPECT_NE(errors[0].find("64"), std::string::npos);
	EXPECT_NE(errors[0].find("16"), std::string::npos);
}

TEST_F(D3D12RootSignature, ASlotPastTheLastIsRefused)
{
	ShaderBytecode vertex = plainVertex;
	vertex.bindings = { ShaderBinding{ ShaderBindingKind::ConstantBuffer, 8, 16 } };
	EXPECT_EQ(create(vertex, plainPixel), nullptr);
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("b8"), std::string::npos);
}
