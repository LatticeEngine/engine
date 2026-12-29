#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/Shader.h"
#include "Vulkan/Device.h"
#include "Vulkan/PipelineLayout.h"

// ADR-0027, section 12, step 7: what the shaders of a pipeline ask for.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::ShaderBinding;
	using lattice::rhi::ShaderBindingKind;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::vulkan::createPipelineLayout;
	using lattice::vulkan::descriptorTypeOf;
	using lattice::vulkan::destroyPipelineLayout;
	using lattice::vulkan::Device;
	using lattice::vulkan::Functions;
	using lattice::vulkan::layoutBindings;
	using lattice::vulkan::PipelineLayout;

	// Only what the layout looks at: no code.
	ShaderBytecode shader(ShaderStage stage, std::vector<ShaderBinding> bindings)
	{
		ShaderBytecode result;
		result.stage = stage;
		result.bindings = std::move(bindings);
		return result;
	}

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

	class VulkanPipelineLayoutOnDevice : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
			device = Device::create();
			ASSERT_NE(device, nullptr);
		}

		void TearDown() override { Logger::getInstance().clearSinks(); }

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
	};

	VKAPI_ATTR VkResult VKAPI_CALL refuseSet(VkDevice, const VkDescriptorSetLayoutCreateInfo*, const VkAllocationCallbacks*, VkDescriptorSetLayout*)
	{
		return VK_ERROR_OUT_OF_HOST_MEMORY;
	}

	VKAPI_ATTR VkResult VKAPI_CALL refuseLayout(VkDevice, const VkPipelineLayoutCreateInfo*, const VkAllocationCallbacks*, VkPipelineLayout*)
	{
		return VK_ERROR_OUT_OF_HOST_MEMORY;
	}
}

TEST(VulkanPipelineLayout, EachKindHasItsDescriptorType)
{
	EXPECT_EQ(descriptorTypeOf(ShaderBindingKind::ConstantBuffer), VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC);
	EXPECT_EQ(descriptorTypeOf(ShaderBindingKind::Texture), VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
	EXPECT_EQ(descriptorTypeOf(ShaderBindingKind::TextureCube), VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
	EXPECT_EQ(descriptorTypeOf(ShaderBindingKind::Sampler), VK_DESCRIPTOR_TYPE_SAMPLER);
	EXPECT_EQ(descriptorTypeOf(ShaderBindingKind::Buffer), VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
	EXPECT_EQ(descriptorTypeOf(ShaderBindingKind::StorageBuffer), VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
	EXPECT_EQ(descriptorTypeOf(ShaderBindingKind::StorageTexture), VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
	EXPECT_EQ(descriptorTypeOf(ShaderBindingKind::StorageTextureArray), VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
}

TEST(VulkanPipelineLayout, APlaceThatTwoShadersReadIsThereOnce)
{
	const ShaderBytecode vertex = shader(ShaderStage::Vertex, { { ShaderBindingKind::ConstantBuffer, 0 } });
	const ShaderBytecode pixel = shader(ShaderStage::Pixel, { { ShaderBindingKind::ConstantBuffer, 0 }, { ShaderBindingKind::Texture, 0 } });
	const std::vector<VkDescriptorSetLayoutBinding> bindings = layoutBindings(std::array{ &vertex, &pixel });

	ASSERT_EQ(bindings.size(), 2u);
	EXPECT_EQ(bindings[0].binding, 0u);
	EXPECT_EQ(bindings[0].descriptorType, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC);
	EXPECT_EQ(bindings[0].descriptorCount, 1u);
	EXPECT_EQ(bindings[0].stageFlags, VkShaderStageFlags{ VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT });
	EXPECT_EQ(bindings[1].binding, 8u);
	EXPECT_EQ(bindings[1].descriptorType, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
	EXPECT_EQ(bindings[1].descriptorCount, 1u);
	EXPECT_EQ(bindings[1].stageFlags, VkShaderStageFlags{ VK_SHADER_STAGE_FRAGMENT_BIT });
}

TEST(VulkanPipelineLayout, TheSameSlotOfEachLetterIsAnotherPlace)
{
	const ShaderBytecode compute = shader(ShaderStage::Compute, { { ShaderBindingKind::ConstantBuffer, 2 }, { ShaderBindingKind::Buffer, 2 },
		{ ShaderBindingKind::Sampler, 2 }, { ShaderBindingKind::StorageTexture, 2 } });
	const std::vector<VkDescriptorSetLayoutBinding> bindings = layoutBindings(std::array{ &compute });

	ASSERT_EQ(bindings.size(), 4u);
	EXPECT_EQ(bindings[0].binding, 2u);
	EXPECT_EQ(bindings[1].binding, 10u);
	EXPECT_EQ(bindings[2].binding, 34u);
	EXPECT_EQ(bindings[3].binding, 42u);
	for (const VkDescriptorSetLayoutBinding& binding : bindings)
		EXPECT_EQ(binding.stageFlags, VkShaderStageFlags{ VK_SHADER_STAGE_COMPUTE_BIT });
}

TEST(VulkanPipelineLayout, ShadersThatReadNothingHaveNoPlace)
{
	const ShaderBytecode vertex = shader(ShaderStage::Vertex, {});
	const ShaderBytecode pixel = shader(ShaderStage::Pixel, {});
	EXPECT_TRUE(layoutBindings(std::array{ &vertex, &pixel }).empty());
	EXPECT_TRUE(layoutBindings({}).empty());
}

TEST_F(VulkanPipelineLayoutOnDevice, IsCreatedWithEveryKindAndWithNone)
{
	std::vector<ShaderBinding> all;
	for (const ShaderBindingKind kind : { ShaderBindingKind::ConstantBuffer, ShaderBindingKind::Texture, ShaderBindingKind::Sampler, ShaderBindingKind::StorageBuffer })
		all.push_back({ kind, 0 });
	all.push_back({ ShaderBindingKind::Buffer, 1 });
	all.push_back({ ShaderBindingKind::TextureCube, 2 });
	all.push_back({ ShaderBindingKind::StorageTexture, 1 });
	all.push_back({ ShaderBindingKind::StorageTextureArray, 2 });
	for (const std::vector<ShaderBinding>& bindings : { all, std::vector<ShaderBinding>{} })
	{
		const ShaderBytecode compute = shader(ShaderStage::Compute, bindings);
		const std::optional<PipelineLayout> layout = createPipelineLayout(device->instance(), device->logicalDevice(), std::array{ &compute });
		ASSERT_TRUE(layout.has_value());
		EXPECT_NE(layout->set, VkDescriptorSetLayout{ VK_NULL_HANDLE });
		EXPECT_NE(layout->layout, VkPipelineLayout{ VK_NULL_HANDLE });
		destroyPipelineLayout(device->instance(), device->logicalDevice(), *layout);
	}
	EXPECT_TRUE(messages.empty()) << messages.front();
	expectNothingLeft();
}

TEST_F(VulkanPipelineLayoutOnDevice, ARefusalOfVulkanIsLoggedAndLeavesNothing)
{
	const ShaderBytecode vertex = shader(ShaderStage::Vertex, { { ShaderBindingKind::ConstantBuffer, 0 } });
	const auto isRefused = [&] {
		messages.clear();
		return !createPipelineLayout(device->instance(), device->logicalDevice(), std::array{ &vertex }).has_value() && messages.size() == 1;
	};
	functions().vkCreatePipelineLayout = refuseLayout;	// the set layout is already there
	EXPECT_TRUE(isRefused());
	functions().vkCreateDescriptorSetLayout = refuseSet;
	EXPECT_TRUE(isRefused());
	expectNothingLeft();
}
