#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/Pipeline.h"
#include "RHI/Shader.h"
#include "Vulkan/Device.h"
#include "Vulkan/Format.h"

// ADR-0027, section 12, step 7: pipelines, made from tests/Shaders/Test.vs.hlsl (one float3 ATTRIBUTE0), Test.ps.hlsl and
// others.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Backend;
	using lattice::rhi::Format;
	using lattice::rhi::kFramesInFlight;
	using lattice::rhi::PipelineDesc;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::VertexAttribute;
	using lattice::vulkan::Device;
	using lattice::vulkan::Functions;
	using lattice::vulkan::Pipeline;

	// Keeps the warnings and the errors of the Renderer: in Debug, those of the validation layer too.
	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& messages) : _messages(messages) {}
		void write(Level level, Category category, std::string_view message, std::string_view) override
		{
			if (category == Category::Renderer && level >= Level::Warn)
				_messages.emplace_back(message);
		}
	private:
		std::vector<std::string>& _messages;
	};

	const std::array<VertexAttribute, 1> kPositionOnly{ { { 0, Format::RGB32Float, 0 } } };

	class VulkanPipeline : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
			device = Device::create();
			ASSERT_NE(device, nullptr);
			vertexShader = load("Test", ShaderStage::Vertex);
			pixelShader = load("Test", ShaderStage::Pixel);
		}

		void TearDown() override { Logger::getInstance().clearSinks(); }

		static ShaderBytecode load(std::string_view name, ShaderStage stage, Backend backend = Backend::Vulkan)
		{
			std::optional<ShaderBytecode> shader = lattice::rhi::loadShader(backend, name, stage);
			EXPECT_TRUE(shader.has_value()) << name;
			return shader.value_or(ShaderBytecode{});
		}

		PipelineDesc validDesc() const
		{
			PipelineDesc desc;
			desc.vertexShader = &vertexShader;
			desc.pixelShader = &pixelShader;
			desc.vertexAttributes = kPositionOnly;
			desc.vertexStride = 12;
			desc.renderTargetFormat = Format::RGBA8UnormSrgb;
			desc.name = "Test pipeline";
			return desc;
		}

		void expectCreated(const PipelineDesc& desc)
		{
			EXPECT_NE(device->pipeline(device->createPipeline(desc)), nullptr);
			for (const std::string& message : messages)
				ADD_FAILURE() << message;
			messages.clear();
		}

		void expectRefused(const PipelineDesc& desc, std::string_view text)
		{
			Logger::getInstance().flush();	// or the same message twice is only counted
			EXPECT_TRUE(device->createPipeline(desc).isNull());
			ASSERT_EQ(messages.size(), 1u);
			EXPECT_NE(messages.front().find(text), std::string::npos) << messages.front();
			messages.clear();
		}

		// The validation layer names here what was not destroyed.
		void expectNothingLeft()
		{
			messages.clear();
			device.reset();
			EXPECT_TRUE(messages.empty()) << messages.front();
		}

		// The table is const only for its users: the instance of the test is not.
		Functions& functions() { return const_cast<Functions&>(device->instance().functions()); }

		std::vector<std::string> messages;
		std::unique_ptr<Device> device;
		ShaderBytecode vertexShader;
		ShaderBytecode pixelShader;
	};

	VKAPI_ATTR VkResult VKAPI_CALL refusePipelines(VkDevice, VkPipelineCache, std::uint32_t, const VkGraphicsPipelineCreateInfo*,
		const VkAllocationCallbacks*, VkPipeline*)
	{
		return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}

	int modulesAsked = 0;
	PFN_vkCreateShaderModule realCreateShaderModule = nullptr;

	VKAPI_ATTR VkResult VKAPI_CALL onlyOneModule(VkDevice device, const VkShaderModuleCreateInfo* info, const VkAllocationCallbacks* allocator, VkShaderModule* module)
	{
		return ++modulesAsked == 1 ? realCreateShaderModule(device, info, allocator, module) : VK_ERROR_OUT_OF_HOST_MEMORY;
	}
}

TEST(VulkanFormat, EachFormatHasItsOwn)
{
	std::vector<VkFormat> seen;
	for (int i = 1; i <= static_cast<int>(Format::BGRA8UnormSrgb); ++i) {
		const VkFormat format = lattice::vulkan::toVulkan(static_cast<Format>(i));
		EXPECT_NE(format, VK_FORMAT_UNDEFINED) << i;
		for (const VkFormat other : seen)
			EXPECT_NE(format, other) << i;
		seen.push_back(format);
	}
	EXPECT_EQ(lattice::vulkan::toVulkan(Format::Unknown), VK_FORMAT_UNDEFINED);
}

TEST_F(VulkanPipeline, KeepsWhatADrawMustMatch)
{
	const PipelineHandle handle = device->createPipeline(validDesc());
	const Pipeline* const pipeline = device->pipeline(handle);
	ASSERT_NE(pipeline, nullptr);
	EXPECT_NE(pipeline->pipeline, VkPipeline{ VK_NULL_HANDLE });
	EXPECT_NE(pipeline->layout.layout, VkPipelineLayout{ VK_NULL_HANDLE });
	EXPECT_EQ(pipeline->renderTargetFormat, Format::RGBA8UnormSrgb);
	EXPECT_EQ(pipeline->depthFormat, Format::Unknown);
	EXPECT_TRUE(pipeline->readsVertices);
	EXPECT_EQ(pipeline->instanceStride, 0u);
	EXPECT_NE(device->createPipeline(validDesc()), handle);
	EXPECT_TRUE(messages.empty()) << messages.front();
	expectNothingLeft();	// nobody destroyed them: the device does
}

TEST_F(VulkanPipeline, EachSettingIsAccepted)
{
	PipelineDesc desc = validDesc();
	desc.name = {};
	expectCreated(desc);
	for (const lattice::rhi::CullMode mode : { lattice::rhi::CullMode::None, lattice::rhi::CullMode::Back, lattice::rhi::CullMode::Front }) {
		desc.cullMode = mode;
		expectCreated(desc);
	}
	desc.depthFormat = Format::D32Float;
	for (const lattice::rhi::DepthCompare compare : { lattice::rhi::DepthCompare::Greater, lattice::rhi::DepthCompare::Equal, lattice::rhi::DepthCompare::Always }) {
		desc.depthCompare = compare;
		expectCreated(desc);
	}
	desc.depthWrite = false;
	expectCreated(desc);
	desc.depthTest = false;
	expectCreated(desc);
	for (const Format format : { Format::RGBA16Float, Format::BGRA8UnormSrgb, Format::RG16Float }) {
		desc.renderTargetFormat = format;
		expectCreated(desc);
	}
}

TEST_F(VulkanPipeline, OnlyADepthNeedsNoPixelShader)
{
	PipelineDesc desc = validDesc();
	desc.renderTargetFormat = Format::Unknown;
	desc.depthFormat = Format::D32Float;
	desc.pixelShader = nullptr;
	expectCreated(desc);
}

TEST_F(VulkanPipeline, ShadersWithResourcesAndWithoutVertices)
{
	const ShaderBytecode fullScreen = load("FullScreen", ShaderStage::Vertex);
	PipelineDesc desc = validDesc();
	desc.vertexShader = &fullScreen;
	desc.vertexAttributes = {};
	desc.vertexStride = 0;
	const PipelineHandle handle = device->createPipeline(desc);
	ASSERT_NE(device->pipeline(handle), nullptr);
	EXPECT_FALSE(device->pipeline(handle)->readsVertices);

	// Two constant buffers, then a texture and its sampler.
	const ShaderBytecode constants = load("Constants", ShaderStage::Vertex);
	desc = validDesc();
	desc.vertexShader = &constants;
	expectCreated(desc);
	const ShaderBytecode textured = load("Textured", ShaderStage::Pixel);
	desc.pixelShader = &textured;
	desc.vertexShader = &fullScreen;
	desc.vertexAttributes = {};
	expectCreated(desc);
}

TEST_F(VulkanPipeline, ShadersThatDoNotAgreeAreRefused)
{
	const ShaderBytecode constants = load("Constants", ShaderStage::Vertex);
	ShaderBytecode pixel = load("Constants", ShaderStage::Pixel);
	PipelineDesc desc = validDesc();
	desc.vertexShader = &constants;
	desc.pixelShader = &pixel;
	const PipelineHandle handle = device->createPipeline(desc);
	ASSERT_NE(device->pipeline(handle), nullptr);
	EXPECT_EQ(device->pipeline(handle)->uses.constantsRead, 0b100101u);	// b0, b2 and b5
	EXPECT_EQ(device->pipeline(handle)->uses.constantSizes[2], 32u);

	for (lattice::rhi::ShaderBinding& binding : pixel.bindings)
		if (binding.slot == 0)
			binding.size = 128;
	expectRefused(desc, "slot b0 is read as 64 bytes by one shader and 128 bytes by the other");
}

TEST_F(VulkanPipeline, AnInstanceBufferHasItsStride)
{
	const ShaderBytecode columns = load("Columns", ShaderStage::Vertex);
	const ShaderBytecode colours = load("Columns", ShaderStage::Pixel);
	const std::array<VertexAttribute, 2> attributes{ { { 0, Format::RG32Float, 0 }, { 1, Format::R32Uint, 0, true } } };
	PipelineDesc desc = validDesc();
	desc.vertexShader = &columns;
	desc.pixelShader = &colours;
	desc.vertexAttributes = attributes;
	desc.vertexStride = 8;
	expectRefused(desc, "instanceStride is 0");
	desc.instanceStride = 4;
	const PipelineHandle handle = device->createPipeline(desc);
	ASSERT_NE(device->pipeline(handle), nullptr);
	EXPECT_EQ(device->pipeline(handle)->instanceStride, 4u);
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanPipeline, AWrongDescriptionIsRefused)
{
	PipelineDesc desc = validDesc();
	desc.vertexShader = nullptr;
	expectRefused(desc, "it needs a vertex shader and a pixel shader");
	desc = validDesc();
	desc.pixelShader = &vertexShader;
	expectRefused(desc, "a shader is not of its stage");
	desc = validDesc();
	desc.renderTargetFormat = Format::Unknown;
	expectRefused(desc, "it draws into nothing");
	desc = validDesc();
	desc.vertexStride = 0;
	expectRefused(desc, "vertexStride is 0");
	desc = validDesc();
	const std::array<VertexAttribute, 1> noFormat{ { { 0, Format::Unknown, 0 } } };
	desc.vertexAttributes = noFormat;
	expectRefused(desc, "attribute 0 has no format");

	// Its bytes would reach the driver as they are.
	desc = validDesc();
	const ShaderBytecode dxil = load("Test", ShaderStage::Pixel, Backend::D3D12);
	desc.pixelShader = &dxil;
	expectRefused(desc, "not SPIR-V");
	desc.pixelShader = &pixelShader;
	const ShaderBytecode empty;
	desc.vertexShader = &empty;
	expectRefused(desc, "not SPIR-V");
	expectNothingLeft();
}

TEST_F(VulkanPipeline, ARefusalOfVulkanIsLoggedAndLeavesNothing)
{
	functions().vkCreateGraphicsPipelines = refusePipelines;
	expectRefused(validDesc(), "Could not create pipeline \"Test pipeline\"");
	realCreateShaderModule = functions().vkCreateShaderModule;
	modulesAsked = 0;
	functions().vkCreateShaderModule = onlyOneModule;
	expectRefused(validDesc(), "Could not create a shader");
	EXPECT_EQ(modulesAsked, 2);
	expectNothingLeft();
}

TEST_F(VulkanPipeline, LivesUntilTheFrameThatDestroyedItIsDone)
{
	const PipelineHandle handle = device->createPipeline(validDesc());
	device->destroy(PipelineHandle{});	// ignored
	device->beginFrame();
	device->destroy(handle);
	device->endFrame();
	EXPECT_NE(device->pipeline(handle), nullptr);
	for (std::uint32_t frame = 0; frame < kFramesInFlight; ++frame) {
		device->beginFrame();
		device->endFrame();
	}
	EXPECT_EQ(device->pipeline(handle), nullptr);

	const PipelineHandle other = device->createPipeline(validDesc());
	device->destroy(other);
	device->waitIdle();
	EXPECT_EQ(device->pipeline(other), nullptr);
	device->destroy(device->createPipeline(validDesc()));	// goes with the device
	expectNothingLeft();
}
