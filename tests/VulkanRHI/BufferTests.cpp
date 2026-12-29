#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "Vulkan/Device.h"

// ADR-0027, section 12, step 6: buffers, and when they are really destroyed.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::BufferDesc;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::BufferUsage;
	using lattice::rhi::kFramesInFlight;
	using lattice::vulkan::Buffer;
	using lattice::vulkan::Device;
	using lattice::vulkan::Functions;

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

	class VulkanBuffer : public testing::Test {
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

		BufferHandle create(BufferUsage usage = BufferUsage::Vertex, std::uint64_t size = 1024, std::uint32_t stride = 32)
		{
			BufferDesc desc;
			desc.usage = usage;
			desc.size = size;
			desc.stride = stride;
			desc.name = "test buffer";
			return device->createBuffer(desc);
		}

		void emptyFrame()
		{
			device->beginFrame();
			device->endFrame();
		}

		// The table is const only for its users: the instance of the test is not.
		Functions& functions() { return const_cast<Functions&>(device->instance().functions()); }

		std::vector<std::string> messages;
		std::unique_ptr<Device> device;
	};

	VKAPI_ATTR VkResult VKAPI_CALL refuseBuffer(VkDevice, const VkBufferCreateInfo*, const VkAllocationCallbacks*, VkBuffer*)
	{
		return VK_ERROR_OUT_OF_HOST_MEMORY;
	}

	VKAPI_ATTR VkResult VKAPI_CALL refuseBind(VkDevice, VkBuffer, VkDeviceMemory, VkDeviceSize)
	{
		return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}
}

TEST_F(VulkanBuffer, OfEachUsageKeepsWhatItWasCreatedWith)
{
	struct Case { BufferUsage usage; std::uint32_t size, stride; };
	for (const Case& c : { Case{ BufferUsage::Vertex, 960, 32 }, Case{ BufferUsage::Index, 36, 2 }, Case{ BufferUsage::Storage, 4800, 48 } }) {
		SCOPED_TRACE(static_cast<int>(c.usage));
		const BufferHandle handle = create(c.usage, c.size, c.stride);
		const Buffer* const buffer = device->buffer(handle);
		ASSERT_NE(buffer, nullptr);
		EXPECT_NE(buffer->buffer, VkBuffer{ VK_NULL_HANDLE });
		EXPECT_NE(buffer->allocation.memory, VkDeviceMemory{ VK_NULL_HANDLE });
		EXPECT_GE(buffer->allocation.size, c.size);
		EXPECT_EQ(buffer->size, c.size);
		EXPECT_EQ(buffer->stride, c.stride);
		EXPECT_EQ(buffer->usage, c.usage);
	}
	device.reset();	// nobody destroyed them: the device does
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanBuffer, TwoDoNotShareTheirPlace)
{
	const BufferHandle first = create();
	const BufferHandle second = create();
	EXPECT_NE(first, second);
	const Buffer* const a = device->buffer(first);
	const Buffer* const b = device->buffer(second);
	ASSERT_TRUE(a && b);
	EXPECT_EQ(a->allocation.memory, b->allocation.memory);	// the same block
	EXPECT_GE(b->allocation.offset, a->allocation.offset + a->size);
}

TEST_F(VulkanBuffer, ALargeOneIsCreatedToo)
{
	EXPECT_NE(device->buffer(create(BufferUsage::Vertex, 100 * 1024 * 1024)), nullptr);
	device.reset();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanBuffer, AWrongDescriptionIsLogged)
{
	struct Case { BufferUsage usage; std::uint64_t size; std::uint32_t stride; };
	std::size_t expected = 0;
	for (const Case& c : { Case{ BufferUsage::Vertex, 0, 32 }, Case{ BufferUsage::Vertex, 1ull << 32, 32 }, Case{ BufferUsage::Index, 36, 3 },
		Case{ BufferUsage::Storage, 36, 6 }, Case{ BufferUsage::Storage, 50, 48 } }) {
		EXPECT_TRUE(create(c.usage, c.size, c.stride).isNull());
		EXPECT_EQ(messages.size(), ++expected);
	}
}

TEST_F(VulkanBuffer, ARefusalOfVulkanIsLoggedAndLeavesNothing)
{
	const PFN_vkCreateBuffer real = functions().vkCreateBuffer;
	functions().vkCreateBuffer = refuseBuffer;
	EXPECT_TRUE(create().isNull());
	EXPECT_EQ(messages.size(), 2u);	// what failed, then which buffer
	functions().vkCreateBuffer = real;
	functions().vkBindBufferMemory = refuseBind;
	EXPECT_TRUE(create().isNull());
	EXPECT_EQ(messages.size(), 4u);

	messages.clear();
	device.reset();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanBuffer, LivesUntilTheFrameThatDestroyedItIsDone)
{
	const BufferHandle buffer = create();
	device->beginFrame();
	device->destroy(buffer);
	EXPECT_NE(device->buffer(buffer), nullptr);
	device->endFrame();
	EXPECT_NE(device->buffer(buffer), nullptr);	// nobody asked the GPU yet

	for (std::uint32_t frame = 0; frame < kFramesInFlight; ++frame)
		emptyFrame();
	EXPECT_EQ(device->buffer(buffer), nullptr);
	device.reset();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanBuffer, WaitIdleDestroysThemAll)
{
	const BufferHandle first = create();
	const BufferHandle second = create();
	const BufferHandle kept = create();
	device->destroy(first);
	device->destroy(second);
	device->waitIdle();
	EXPECT_EQ(device->buffer(first), nullptr);
	EXPECT_EQ(device->buffer(second), nullptr);
	EXPECT_NE(device->buffer(kept), nullptr);
}

TEST_F(VulkanBuffer, ItsPlaceIsUsedAgain)
{
	const BufferHandle first = create();
	const VkDeviceSize offset = device->buffer(first)->allocation.offset;
	device->destroy(first);
	device->waitIdle();
	const BufferHandle second = create();
	ASSERT_NE(device->buffer(second), nullptr);
	EXPECT_EQ(device->buffer(second)->allocation.offset, offset);
	EXPECT_NE(first, second);	// the old handle stays dead
}

TEST_F(VulkanBuffer, ThoseWaitingGoWithTheDevice)
{
	device->destroy(create());
	device->destroy(BufferHandle{});	// ignored
	device.reset();
	EXPECT_TRUE(messages.empty()) << messages.front();
}
