#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"
#include "Vulkan/MemoryAllocator.h"
#include "Vulkan/PhysicalDevice.h"

// ADR-0027, section 8: blocks of video memory, cut in pieces. The first tests need no graphics card.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::vulkan::Allocation;
	using lattice::vulkan::chooseMemoryType;
	using lattice::vulkan::Functions;
	using lattice::vulkan::Instance;
	using lattice::vulkan::LogicalDevice;
	using lattice::vulkan::MemoryAllocator;
	using lattice::vulkan::MemoryContent;
	using lattice::vulkan::MemoryUse;
	using lattice::vulkan::PhysicalDevice;
	using lattice::vulkan::pickPhysicalDevice;

	constexpr VkMemoryPropertyFlags kLocal = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
	constexpr VkMemoryPropertyFlags kShared = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
	constexpr VkMemoryPropertyFlags kCached = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
	constexpr std::uint32_t kAll = 0xFFFFFFFF;
	constexpr VkDeviceSize kMiB = 1024 * 1024;

	VkPhysicalDeviceMemoryProperties cardWith(const std::vector<VkMemoryPropertyFlags>& types)
	{
		VkPhysicalDeviceMemoryProperties properties{};
		properties.memoryTypeCount = static_cast<std::uint32_t>(types.size());
		for (std::size_t i = 0; i < types.size(); ++i)
			properties.memoryTypes[i].propertyFlags = types[i];
		return properties;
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

	class VulkanMemory : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			instance = Instance::create();
			ASSERT_NE(instance, nullptr);
			card = pickPhysicalDevice(*instance);
			ASSERT_TRUE(card.has_value());
			device = LogicalDevice::create(*instance, *card);
			ASSERT_NE(device, nullptr);
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
			allocator = std::make_unique<MemoryAllocator>(*instance, *card, *device);
		}

		void TearDown() override { Logger::getInstance().clearSinks(); }

		std::optional<Allocation> allocate(VkDeviceSize size, VkDeviceSize alignment = 256, MemoryUse use = MemoryUse::Gpu,
			MemoryContent content = MemoryContent::Buffer)
		{
			return allocator->allocate({ size, alignment, kAll }, use, content);
		}

		// The table is const only for its users: the instance of the test is not.
		Functions& functions() { return const_cast<Functions&>(instance->functions()); }

		// Destroys everything: the validation layer complains if some memory was not given back.
		void destroyAll()
		{
			allocator.reset();
			device.reset();
			instance.reset();
		}

		// The members are destroyed from the last one: the allocator goes before the device.
		std::vector<std::string> messages;
		std::unique_ptr<Instance> instance;
		std::optional<PhysicalDevice> card;
		std::unique_ptr<LogicalDevice> device;
		std::unique_ptr<MemoryAllocator> allocator;
	};

	VKAPI_ATTR VkResult VKAPI_CALL noMemory(VkDevice, const VkMemoryAllocateInfo*, const VkAllocationCallbacks*, VkDeviceMemory*)
	{
		return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}

	VKAPI_ATTR VkResult VKAPI_CALL cannotMap(VkDevice, VkDeviceMemory, VkDeviceSize, VkDeviceSize, VkMemoryMapFlags, void**)
	{
		return VK_ERROR_MEMORY_MAP_FAILED;
	}
}

TEST(VulkanMemoryType, OfAGraphicsCard)
{
	// Its own memory, the one of the computer in two flavours, and a small part of its own that the program reaches.
	const VkPhysicalDeviceMemoryProperties properties = cardWith({ 0, kLocal, kShared, kShared | kCached, kLocal | kShared });
	EXPECT_EQ(chooseMemoryType(properties, kAll, MemoryUse::Gpu), 1u);
	EXPECT_EQ(chooseMemoryType(properties, kAll, MemoryUse::Upload), 2u);
	EXPECT_EQ(chooseMemoryType(properties, kAll, MemoryUse::Readback), 3u);
}

TEST(VulkanMemoryType, OfAProcessorThatDraws)
{
	// One memory for all, as with lavapipe or some laptops.
	const VkPhysicalDeviceMemoryProperties properties = cardWith({ kLocal | kShared | kCached });
	for (const MemoryUse use : { MemoryUse::Gpu, MemoryUse::Upload, MemoryUse::Readback })
		EXPECT_EQ(chooseMemoryType(properties, kAll, use), 0u);
}

TEST(VulkanMemoryType, OnlyAmongThoseTheResourceAccepts)
{
	const VkPhysicalDeviceMemoryProperties properties = cardWith({ kLocal, kShared, kLocal | kShared });
	EXPECT_EQ(chooseMemoryType(properties, 0b110, MemoryUse::Gpu), 2u);
	EXPECT_EQ(chooseMemoryType(properties, 0b010, MemoryUse::Gpu), 1u);		// slower, but it works
	EXPECT_EQ(chooseMemoryType(properties, 0b001, MemoryUse::Upload), std::nullopt);
	EXPECT_EQ(chooseMemoryType(properties, 0, MemoryUse::Gpu), std::nullopt);
}

TEST(VulkanMemoryType, NeverASpecialOne)
{
	const VkPhysicalDeviceMemoryProperties properties = cardWith({ kLocal | VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT,
		kShared | VK_MEMORY_PROPERTY_DEVICE_COHERENT_BIT_AMD, kLocal | VK_MEMORY_PROPERTY_PROTECTED_BIT });
	for (const MemoryUse use : { MemoryUse::Gpu, MemoryUse::Upload, MemoryUse::Readback })
		EXPECT_EQ(chooseMemoryType(properties, kAll, use), std::nullopt);
}

TEST_F(VulkanMemory, SmallResourcesShareABlock)
{
	EXPECT_EQ(allocator->blockCount(), 0u);
	const std::optional<Allocation> first = allocate(1000);
	const std::optional<Allocation> second = allocate(1000);
	ASSERT_TRUE(first && second);
	EXPECT_EQ(allocator->blockCount(), 1u);
	EXPECT_EQ(first->memory, second->memory);
	EXPECT_EQ(first->offset, 0u);
	EXPECT_EQ(second->offset, 1024u);	// the next multiple of 256
	allocator->release(*first);
	allocator->release(*second);
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanMemory, BuffersAndTexturesAreApart)
{
	const std::optional<Allocation> buffer = allocate(1000);
	const std::optional<Allocation> texture = allocate(1000, 256, MemoryUse::Gpu, MemoryContent::Texture);
	ASSERT_TRUE(buffer && texture);
	EXPECT_NE(buffer->memory, texture->memory);
	EXPECT_EQ(allocator->blockCount(), 2u);
	allocator->release(*buffer);
	allocator->release(*texture);
}

TEST_F(VulkanMemory, ALargeResourceHasItsOwnBlock)
{
	const std::optional<Allocation> half = allocate(MemoryAllocator::kBlockSize / 2);
	const std::optional<Allocation> large = allocate(MemoryAllocator::kBlockSize / 2 + 1);
	const std::optional<Allocation> larger = allocate(100 * kMiB);
	ASSERT_TRUE(half && large && larger);
	EXPECT_EQ(allocator->blockCount(), 3u);
	EXPECT_EQ(larger->offset, 0u);
	allocator->release(*large);
	allocator->release(*larger);
	EXPECT_EQ(allocator->blockCount(), 1u);	// given back at once
	allocator->release(*half);
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanMemory, KeepsOnlyOneEmptyBlock)
{
	std::vector<Allocation> pieces;
	for (int i = 0; i < 6; ++i) {	// two per block
		const std::optional<Allocation> piece = allocate(30 * kMiB);
		ASSERT_TRUE(piece.has_value());
		pieces.push_back(*piece);
	}
	EXPECT_EQ(allocator->blockCount(), 3u);
	for (const Allocation& piece : pieces)
		allocator->release(piece);
	EXPECT_EQ(allocator->blockCount(), 1u);
	const std::optional<Allocation> again = allocate(1000);
	ASSERT_TRUE(again.has_value());
	EXPECT_EQ(allocator->blockCount(), 1u);
	allocator->release(*again);
}

TEST_F(VulkanMemory, TheProgramReachesWhatItSharesWithTheCard)
{
	for (const MemoryUse use : { MemoryUse::Upload, MemoryUse::Readback }) {
		SCOPED_TRACE(static_cast<int>(use));
		const std::optional<Allocation> first = allocate(5000, 256, use);
		const std::optional<Allocation> second = allocate(5000, 256, use);
		const std::optional<Allocation> large = allocate(40 * kMiB, 256, use);
		ASSERT_TRUE(first && second && large);
		ASSERT_TRUE(first->mapped && second->mapped && large->mapped);
		std::memset(first->mapped, 1, 5000);
		std::memset(second->mapped, 2, 5000);
		std::memset(large->mapped, 3, 40 * kMiB);
		EXPECT_EQ(first->mapped[4999], std::byte{ 1 });
		EXPECT_EQ(second->mapped[0], std::byte{ 2 });
		allocator->release(*first);
		allocator->release(*second);
		allocator->release(*large);
	}
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanMemory, ManyRandomPiecesNeverOverlap)
{
	std::mt19937 random(42);	// the same numbers each time
	std::map<VkDeviceMemory, std::map<VkDeviceSize, VkDeviceSize>> used;	// for each block: where a piece begins and ends
	std::vector<Allocation> pieces;
	for (int i = 0; i < 5000; ++i) {
		if (random() % 5 < 3) {
			const VkDeviceSize size = 1 + random() % (256 * 1024);
			const VkDeviceSize alignment = VkDeviceSize{ 1 } << (random() % 17);	// 1 to 64 KiB
			const std::optional<Allocation> piece = allocate(size, alignment);
			ASSERT_TRUE(piece.has_value());
			ASSERT_EQ(piece->offset % alignment, 0u);
			ASSERT_LE(piece->offset + size, MemoryAllocator::kBlockSize);
			std::map<VkDeviceSize, VkDeviceSize>& block = used[piece->memory];
			const auto after = block.lower_bound(piece->offset);
			ASSERT_TRUE(after == block.end() || piece->offset + size <= after->first);
			ASSERT_TRUE(after == block.begin() || std::prev(after)->second <= piece->offset);
			block[piece->offset] = piece->offset + size;
			pieces.push_back(*piece);
		}
		else if (!pieces.empty()) {
			const std::size_t chosen = random() % pieces.size();
			used[pieces[chosen].memory].erase(pieces[chosen].offset);
			allocator->release(pieces[chosen]);
			pieces[chosen] = pieces.back();
			pieces.pop_back();
		}
	}
	EXPECT_LE(allocator->blockCount(), 4u);	// about 1000 pieces of 128 KiB
	for (const Allocation& piece : pieces)
		allocator->release(piece);
	EXPECT_EQ(allocator->blockCount(), 1u);
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanMemory, ARefusalIsLogged)
{
	const PFN_vkAllocateMemory real = functions().vkAllocateMemory;
	functions().vkAllocateMemory = noMemory;
	allocator = std::make_unique<MemoryAllocator>(*instance, *card, *device);
	EXPECT_FALSE(allocate(1000).has_value());
	EXPECT_FALSE(allocate(100 * kMiB).has_value());
	EXPECT_EQ(messages.size(), 2u);
	EXPECT_EQ(allocator->blockCount(), 0u);

	functions().vkAllocateMemory = real;
	functions().vkMapMemory = cannotMap;
	allocator = std::make_unique<MemoryAllocator>(*instance, *card, *device);
	EXPECT_FALSE(allocate(1000, 256, MemoryUse::Upload).has_value());
	EXPECT_EQ(messages.size(), 3u);
	messages.clear();
	destroyAll();
	EXPECT_TRUE(messages.empty()) << messages.front();	// the block that could not be opened was given back
}

TEST_F(VulkanMemory, MoreThanTheCardHasIsRefused)
{
	EXPECT_FALSE(allocate(VkDeviceSize{ 1 } << 50).has_value());
	EXPECT_EQ(messages.size(), 1u);
	EXPECT_FALSE(allocator->allocate({ 1000, 256, 0 }, MemoryUse::Gpu, MemoryContent::Buffer).has_value());	// accepts no type
	EXPECT_EQ(messages.size(), 2u);
}

TEST_F(VulkanMemory, AForgottenPieceIsLoggedAtTheEnd)
{
	ASSERT_TRUE(allocate(1000).has_value());
	destroyAll();
	EXPECT_EQ(messages.size(), 1u);
}
