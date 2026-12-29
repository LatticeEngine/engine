#include <gtest/gtest.h>

#include <cstdint>
#include <set>
#include <string>

#include "Vulkan/Functions.h"

// ADR-0027, section 5: the functions of Vulkan, loaded from vulkan-1.dll.

namespace {
	using lattice::vulkan::Functions;
	using lattice::vulkan::loadGlobalFunctions;

	class VulkanFunctions : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			ASSERT_TRUE(loadGlobalFunctions(functions));

			// Two pointers at the same address: a name was given twice to load(). Calling the wrong function
			// would crash, or worse, so the test stops here.
			const std::set<std::uintptr_t> addresses = {
				reinterpret_cast<std::uintptr_t>(functions.vkGetInstanceProcAddr),
				reinterpret_cast<std::uintptr_t>(functions.vkEnumerateInstanceVersion),
				reinterpret_cast<std::uintptr_t>(functions.vkEnumerateInstanceLayerProperties),
				reinterpret_cast<std::uintptr_t>(functions.vkEnumerateInstanceExtensionProperties),
				reinterpret_cast<std::uintptr_t>(functions.vkCreateInstance)
			};
			ASSERT_EQ(addresses.size(), 5u) << "two functions of the table have the same address";
		}

		Functions functions;
	};
}

TEST_F(VulkanFunctions, TheVersionIsAtLeastTheOneTheEngineNeeds)
{
	std::uint32_t version = 0;
	ASSERT_EQ(functions.vkEnumerateInstanceVersion(&version), VK_SUCCESS);
	EXPECT_GE(version, VK_API_VERSION_1_3) << VK_API_VERSION_MAJOR(version) << "." << VK_API_VERSION_MINOR(version);
	RecordProperty("version", std::to_string(VK_API_VERSION_MAJOR(version)) + "." + std::to_string(VK_API_VERSION_MINOR(version)));
}

TEST_F(VulkanFunctions, LayersAndExtensionsCanBeListed)
{
	std::uint32_t count = 0;
	EXPECT_EQ(functions.vkEnumerateInstanceLayerProperties(&count, nullptr), VK_SUCCESS);
	EXPECT_EQ(functions.vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr), VK_SUCCESS);
	EXPECT_GT(count, 0u);
}
