#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/ShaderFile.h"
#include "Vulkan/DescriptorPools.h"
#include "Vulkan/Device.h"
#include "Vulkan/PipelineLayout.h"

// The descriptor sets of the command lists.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::ShaderBindingKind;
	using lattice::vulkan::DescriptorPools;
	using lattice::vulkan::Device;
	using lattice::vulkan::Functions;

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

	class VulkanDescriptorPools : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
			device = Device::create();
			ASSERT_NE(device, nullptr);

			// All the constant buffers a pipeline can have.
			lattice::rhi::ShaderBytecode shader;
			for (std::uint8_t slot = 0; slot < lattice::rhi::kMaxConstantBufferSlots; ++slot)
				shader.bindings.push_back({ ShaderBindingKind::ConstantBuffer, slot, 16 });
			layout = createPipelineLayout(device->instance(), device->logicalDevice(), std::array<const lattice::rhi::ShaderBytecode*, 1>{ &shader });
			ASSERT_TRUE(layout.has_value());
			pools = std::make_unique<DescriptorPools>(device->instance(), device->logicalDevice());
		}

		void TearDown() override
		{
			pools.reset();
			if (layout)
				destroyPipelineLayout(device->instance(), device->logicalDevice(), *layout);
			device.reset();
			EXPECT_TRUE(messages.empty()) << messages.front();
			Logger::getInstance().clearSinks();
		}

		// The table is const only for its users: the instance of the test is not.
		Functions& functions() { return const_cast<Functions&>(device->instance().functions()); }

		std::vector<std::string> messages;
		std::unique_ptr<Device> device;
		std::optional<lattice::vulkan::PipelineLayout> layout;
		std::unique_ptr<DescriptorPools> pools;
	};

	VKAPI_ATTR VkResult VKAPI_CALL refusePool(VkDevice, const VkDescriptorPoolCreateInfo*, const VkAllocationCallbacks*, VkDescriptorPool*)
	{
		return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}
	VKAPI_ATTR VkResult VKAPI_CALL alwaysEmpty(VkDevice, const VkDescriptorSetAllocateInfo*, VkDescriptorSet*)
	{
		return VK_ERROR_OUT_OF_POOL_MEMORY;
	}
}

TEST_F(VulkanDescriptorPools, AnEmptyPoolIsFollowedByAnother)
{
	EXPECT_EQ(pools->poolCount(), 0u);
	const auto takeMany = [&] {
		std::set<VkDescriptorSet> sets;
		for (std::uint32_t i = 0; i < DescriptorPools::kSetsPerPool * 2; ++i)
			sets.insert(pools->allocate(layout->set));
		EXPECT_EQ(sets.size(), DescriptorPools::kSetsPerPool * 2);
		EXPECT_FALSE(sets.contains(VK_NULL_HANDLE));
	};
	takeMany();
	const std::size_t count = pools->poolCount();	// lavapipe gives more sets than a pool has: 1 there
	EXPECT_GE(count, 1u);
	EXPECT_LE(count, 2u);

	// After reset(), the same pools are enough.
	for (int i = 0; i < 3; ++i) {
		pools->reset();
		takeMany();
	}
	EXPECT_EQ(pools->poolCount(), count);
}

TEST_F(VulkanDescriptorPools, ARefusalOfVulkanIsLogged)
{
	const PFN_vkCreateDescriptorPool create = functions().vkCreateDescriptorPool;
	functions().vkCreateDescriptorPool = refusePool;
	EXPECT_EQ(pools->allocate(layout->set), VkDescriptorSet{ VK_NULL_HANDLE });
	EXPECT_EQ(messages.size(), 1u);
	EXPECT_EQ(pools->poolCount(), 0u);
	functions().vkCreateDescriptorPool = create;

	// A new pool that is empty: it gives up, it does not try for ever.
	const PFN_vkAllocateDescriptorSets allocate = functions().vkAllocateDescriptorSets;
	functions().vkAllocateDescriptorSets = alwaysEmpty;
	EXPECT_EQ(pools->allocate(layout->set), VkDescriptorSet{ VK_NULL_HANDLE });
	EXPECT_EQ(messages.size(), 2u);
	functions().vkAllocateDescriptorSets = allocate;
	messages.clear();
	EXPECT_NE(pools->allocate(layout->set), VkDescriptorSet{ VK_NULL_HANDLE });
}
