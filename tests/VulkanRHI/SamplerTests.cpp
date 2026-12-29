#include <gtest/gtest.h>

#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/Sampler.h"
#include "Vulkan/Device.h"
#include "Vulkan/Sampler.h"

// ADR-0027, section 12, step 8: the samplers of the Vulkan backend. What they do to an image is in RHI/TextureBindingTests.cpp.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::AddressMode;
	using lattice::rhi::Filter;
	using lattice::rhi::SamplerDesc;
	using lattice::rhi::SamplerHandle;
	using lattice::vulkan::Device;
	using lattice::vulkan::Functions;
	using lattice::vulkan::samplerInfoOf;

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

	class VulkanSampler : public testing::Test {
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
		void TearDown() override
		{
			device.reset();		// the validation layer names here what was not destroyed
			EXPECT_TRUE(messages.empty()) << messages.front();
			Logger::getInstance().clearSinks();
		}
		void expectRefused(const SamplerDesc& desc, std::string_view text)
		{
			Logger::getInstance().flush();
			EXPECT_TRUE(device->createSampler(desc).isNull());
			ASSERT_EQ(messages.size(), 1u);
			EXPECT_NE(messages.front().find(text), std::string::npos) << messages.front();
			messages.clear();
		}

		std::vector<std::string> messages;
		std::unique_ptr<Device> device;
	};

	VKAPI_ATTR VkResult VKAPI_CALL refuseSampler(VkDevice, const VkSamplerCreateInfo*, const VkAllocationCallbacks*, VkSampler*)
	{
		return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}
}

TEST(VulkanSamplerInfo, EachFieldGoesToVulkan)
{
	const VkSamplerCreateInfo smooth = samplerInfoOf({});
	EXPECT_EQ(smooth.magFilter, VK_FILTER_LINEAR);
	EXPECT_EQ(smooth.minFilter, VK_FILTER_LINEAR);
	EXPECT_EQ(smooth.mipmapMode, VK_SAMPLER_MIPMAP_MODE_LINEAR);
	EXPECT_EQ(smooth.addressModeU, VK_SAMPLER_ADDRESS_MODE_REPEAT);
	EXPECT_EQ(smooth.addressModeV, VK_SAMPLER_ADDRESS_MODE_REPEAT);
	EXPECT_EQ(smooth.anisotropyEnable, VK_FALSE);
	EXPECT_EQ(smooth.maxLod, VK_LOD_CLAMP_NONE);

	const VkSamplerCreateInfo sharp = samplerInfoOf({ Filter::Nearest, Filter::Nearest, AddressMode::Clamp, AddressMode::Mirror, 1, -1.5f });
	EXPECT_EQ(sharp.magFilter, VK_FILTER_NEAREST);
	EXPECT_EQ(sharp.minFilter, VK_FILTER_NEAREST);
	EXPECT_EQ(sharp.mipmapMode, VK_SAMPLER_MIPMAP_MODE_NEAREST);
	EXPECT_EQ(sharp.addressModeU, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
	EXPECT_EQ(sharp.addressModeV, VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT);
	EXPECT_EQ(sharp.mipLodBias, -1.5f);

	SamplerDesc floor;
	floor.maxAnisotropy = 8;
	EXPECT_EQ(samplerInfoOf(floor).anisotropyEnable, VK_TRUE);
	EXPECT_EQ(samplerInfoOf(floor).maxAnisotropy, 8.0f);
}

TEST_F(VulkanSampler, TheSameDescriptionGivesTheSameHandle)
{
	const SamplerDesc sharp{ Filter::Nearest, Filter::Nearest };
	const SamplerHandle first = device->createSampler({});
	const SamplerHandle second = device->createSampler(sharp);
	ASSERT_FALSE(first.isNull() || second.isNull());
	EXPECT_NE(first, second);
	EXPECT_EQ(device->createSampler({}), first);
	EXPECT_EQ(device->createSampler(sharp), second);
	ASSERT_NE(device->samplerDesc(second), nullptr);
	EXPECT_EQ(*device->samplerDesc(second), sharp);
	EXPECT_EQ(device->samplerDesc({}), nullptr);
}

TEST_F(VulkanSampler, VulkanAcceptsEveryDescription)
{
	for (const Filter filter : { Filter::Nearest, Filter::Linear })
		for (const Filter mipFilter : { Filter::Nearest, Filter::Linear })
			for (const AddressMode mode : { AddressMode::Repeat, AddressMode::Clamp, AddressMode::Mirror })
				for (const float bias : { -2.0f, 0.0f, 2.0f })
					EXPECT_FALSE(device->createSampler({ filter, mipFilter, mode, mode, 1, bias }).isNull());
	SamplerDesc floor;
	floor.maxAnisotropy = lattice::rhi::kMaxAnisotropy;
	EXPECT_FALSE(device->createSampler(floor).isNull());
}

TEST_F(VulkanSampler, RefusesAWrongDescription)
{
	SamplerDesc desc;
	desc.maxAnisotropy = 0;
	expectRefused(desc, "maxAnisotropy is 0");
	desc.maxAnisotropy = 17;
	expectRefused(desc, "maxAnisotropy is 17");
	desc.maxAnisotropy = 2;
	desc.filter = Filter::Nearest;
	expectRefused(desc, "both filters to be Linear");
	desc = {};
	desc.mipBias = 2.5f;
	expectRefused(desc, "its mipBias is 2.5");
	desc.mipBias = std::numeric_limits<float>::quiet_NaN();
	expectRefused(desc, "its mipBias is");
}

TEST_F(VulkanSampler, ARefusalOfVulkanIsLogged)
{
	Functions& table = const_cast<Functions&>(device->instance().functions());
	const PFN_vkCreateSampler real = table.vkCreateSampler;
	table.vkCreateSampler = refuseSampler;
	expectRefused({}, "Could not create a Vulkan sampler");
	table.vkCreateSampler = real;
	EXPECT_FALSE(device->createSampler({}).isNull());
}
