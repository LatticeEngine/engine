#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "Vulkan/Instance.h"
#include "Vulkan/PhysicalDevice.h"

// ADR-0027, section 5: the choice of the graphics card. The cards are those of this machine.

namespace {
	using lattice::vulkan::Instance;
	using lattice::vulkan::PhysicalDevice;
	using lattice::vulkan::pickPhysicalDevice;

	class VulkanPhysicalDevice : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			instance = Instance::create();
			ASSERT_NE(instance, nullptr);
			picked = pickPhysicalDevice(*instance);
			ASSERT_TRUE(picked.has_value());
			RecordProperty("card", picked->name);
		}

		VkPhysicalDeviceProperties propertiesOf(VkPhysicalDevice device) const
		{
			VkPhysicalDeviceProperties properties{};
			instance->functions().vkGetPhysicalDeviceProperties(device, &properties);
			return properties;
		}

		std::unique_ptr<Instance> instance;
		std::optional<PhysicalDevice> picked;
	};

	// Keeps the messages of the Renderer.
	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& messages) : _messages(messages) {}
		void write(lattice::logging::Level, lattice::logging::Category category, std::string_view message, std::string_view) override
		{
			if (category == lattice::logging::Category::Renderer)
				_messages.emplace_back(message);
		}
	private:
		std::vector<std::string>& _messages;
	};

	// A card that lacks one feature: asks the real one, then clears it. It looks for the structure as Vulkan does.
	PFN_vkGetPhysicalDeviceFeatures2 realFeatures = nullptr;
	std::string_view removedFeature;

	VKAPI_ATTR void VKAPI_CALL featuresWithoutOne(VkPhysicalDevice device, VkPhysicalDeviceFeatures2* features)
	{
		realFeatures(device, features);
		if (removedFeature == "textureCompressionBC")
			features->features.textureCompressionBC = VK_FALSE;
		for (auto* next = static_cast<VkBaseOutStructure*>(features->pNext); next != nullptr; next = next->pNext) {
			if (next->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES && removedFeature == "shaderDrawParameters")
				reinterpret_cast<VkPhysicalDeviceVulkan11Features*>(next)->shaderDrawParameters = VK_FALSE;
			if (next->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES && removedFeature == "scalarBlockLayout")
				reinterpret_cast<VkPhysicalDeviceVulkan12Features*>(next)->scalarBlockLayout = VK_FALSE;
		}
	}

	// A card with the families of our choice.
	std::vector<VkQueueFlags> fakeFamilies;

	VKAPI_ATTR void VKAPI_CALL chosenFamilies(VkPhysicalDevice, std::uint32_t* count, VkQueueFamilyProperties* families)
	{
		if (families == nullptr) {
			*count = static_cast<std::uint32_t>(fakeFamilies.size());
			return;
		}
		for (std::uint32_t i = 0; i < *count; ++i)
			families[i] = { fakeFamilies[i], 1, 0, { 1, 1, 1 } };
	}
}

TEST_F(VulkanPhysicalDevice, HasItsNameAndTheVersionTheEngineNeeds)
{
	ASSERT_NE(picked->handle, VkPhysicalDevice{ VK_NULL_HANDLE });
	const VkPhysicalDeviceProperties properties = propertiesOf(picked->handle);
	EXPECT_EQ(picked->name, properties.deviceName);
	EXPECT_GE(properties.apiVersion, VK_API_VERSION_1_3);
}

TEST_F(VulkanPhysicalDevice, IsARealCardIfThereIsOne)
{
	std::uint32_t count = 0;
	ASSERT_EQ(instance->functions().vkEnumeratePhysicalDevices(instance->handle(), &count, nullptr), VK_SUCCESS);
	std::vector<VkPhysicalDevice> devices(count);
	ASSERT_EQ(instance->functions().vkEnumeratePhysicalDevices(instance->handle(), &count, devices.data()), VK_SUCCESS);

	const auto isRealCard = [this](VkPhysicalDevice device) {
		const VkPhysicalDeviceProperties properties = propertiesOf(device);
		return properties.apiVersion >= VK_API_VERSION_1_3 && properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
	};
	if (std::none_of(devices.begin(), devices.end(), isRealCard))
		GTEST_SKIP() << "this machine has no graphics card of its own";
	EXPECT_TRUE(isRealCard(picked->handle)) << picked->name;
}

TEST_F(VulkanPhysicalDevice, ItsFamiliesAcceptTheWorkOfTheirQueue)
{
	std::uint32_t count = 0;
	instance->functions().vkGetPhysicalDeviceQueueFamilyProperties(picked->handle, &count, nullptr);
	std::vector<VkQueueFamilyProperties> families(count);
	instance->functions().vkGetPhysicalDeviceQueueFamilyProperties(picked->handle, &count, families.data());

	ASSERT_LT(picked->families.graphics, count);
	ASSERT_LT(picked->families.compute, count);
	constexpr VkQueueFlags kDrawAndCompute = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
	EXPECT_EQ(families[picked->families.graphics].queueFlags & kDrawAndCompute, kDrawAndCompute);
	EXPECT_NE(families[picked->families.compute].queueFlags & VK_QUEUE_COMPUTE_BIT, 0u);
}

TEST_F(VulkanPhysicalDevice, TheComputeFamilyIsApartIfThereIsOne)
{
	auto& functions = const_cast<lattice::vulkan::Functions&>(instance->functions());
	functions.vkGetPhysicalDeviceQueueFamilyProperties = chosenFamilies;
	constexpr VkQueueFlags kAll = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
	constexpr VkQueueFlags kCompute = VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;

	// In any order, and the first of each kind.
	fakeFamilies = { VK_QUEUE_TRANSFER_BIT, kCompute, kAll, kCompute, kAll };
	std::optional<PhysicalDevice> card = pickPhysicalDevice(*instance);
	ASSERT_TRUE(card.has_value());
	EXPECT_EQ(card->families.graphics, 2u);
	EXPECT_EQ(card->families.compute, 1u);

	// None apart: the same family does both.
	fakeFamilies = { VK_QUEUE_TRANSFER_BIT, kAll };
	card = pickPhysicalDevice(*instance);
	ASSERT_TRUE(card.has_value());
	EXPECT_EQ(card->families.graphics, 1u);
	EXPECT_EQ(card->families.compute, 1u);

	// A card that cannot draw.
	fakeFamilies = { kCompute, VK_QUEUE_TRANSFER_BIT };
	EXPECT_FALSE(pickPhysicalDevice(*instance).has_value());
}

TEST_F(VulkanPhysicalDevice, IsRefusedWhenAFeatureIsMissing)
{
	// The table is const only for its users: the instance of the test is not.
	auto& functions = const_cast<lattice::vulkan::Functions&>(instance->functions());
	realFeatures = functions.vkGetPhysicalDeviceFeatures2;
	functions.vkGetPhysicalDeviceFeatures2 = featuresWithoutOne;

	// One in each structure.
	for (const std::string_view feature : { "textureCompressionBC", "shaderDrawParameters", "scalarBlockLayout" }) {
		SCOPED_TRACE(feature);
		removedFeature = feature;
		std::vector<std::string> messages;
		lattice::Logger& logger = lattice::Logger::getInstance();
		logger.clearSinks();
		logger.addSink(std::make_unique<CaptureSink>(messages));
		const std::optional<PhysicalDevice> card = pickPhysicalDevice(*instance);
		logger.clearSinks();

		EXPECT_FALSE(card.has_value());
		EXPECT_TRUE(std::any_of(messages.begin(), messages.end(), [&](const std::string& message) {
			return message.find(picked->name) != std::string::npos && message.find(feature) != std::string::npos;
		}));
	}
	functions.vkGetPhysicalDeviceFeatures2 = realFeatures;
}
