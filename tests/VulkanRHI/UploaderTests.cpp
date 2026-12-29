#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "Vulkan/CommandList.h"
#include "Vulkan/Device.h"
#include "Vulkan/MemoryAllocator.h"
#include "Vulkan/Uploader.h"

// ADR-0027, section 12, step 6: the bytes that the program gives to a buffer are the ones the GPU finds there.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::BufferDesc;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::BufferUsage;
	using lattice::rhi::QueueType;
	using lattice::vulkan::Buffer;
	using lattice::vulkan::CommandList;
	using lattice::vulkan::destroyBuffer;
	using lattice::vulkan::Device;
	using lattice::vulkan::Functions;
	using lattice::vulkan::makeBuffer;
	using lattice::vulkan::MemoryAllocator;
	using lattice::vulkan::MemoryUse;
	using lattice::vulkan::Uploader;

	using Bytes = std::vector<std::byte>;

	Bytes numbered(std::size_t size, unsigned first = 0)
	{
		Bytes bytes(size);
		for (std::size_t i = 0; i < size; ++i)
			bytes[i] = static_cast<std::byte>((first + i * 7 + i / 256) & 0xFF);
		return bytes;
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

	class VulkanUpload : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
			device = Device::create();
			ASSERT_NE(device, nullptr);
			memory = std::make_unique<MemoryAllocator>(device->instance(), device->card(), device->logicalDevice());
		}

		void TearDown() override
		{
			if (device != nullptr)
				device->waitIdle();
			memory.reset();
			Logger::getInstance().clearSinks();
		}

		BufferHandle create(const Bytes& data, BufferUsage usage = BufferUsage::Vertex)
		{
			BufferDesc desc;
			desc.usage = usage;
			desc.size = data.size();
			desc.stride = 4;
			desc.initialData = data.data();
			desc.name = "test buffer";
			return device->createBuffer(desc);
		}

		// What a buffer holds, copied by a list of this queue, sent through the RHI as those of the engine.
		Bytes read(BufferHandle handle, QueueType queue = QueueType::Graphics)
		{
			const Buffer* const source = device->buffer(handle);
			if (source == nullptr)
				return {};
			const std::optional<Buffer> copy = makeBuffer(device->instance(), device->card(), device->logicalDevice(), *memory, source->size,
				VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Readback);
			const std::unique_ptr<lattice::rhi::CommandList> list = device->createCommandList(queue);
			if (!copy || list == nullptr)
				return {};

			const VkCommandBuffer commands = [&] {
				list->begin();
				return static_cast<CommandList&>(*list).handle();
			}();
			const VkBufferCopy region{ 0, 0, source->size };
			functions().vkCmdCopyBuffer(commands, source->buffer, copy->buffer, 1, &region);
			VkMemoryBarrier2 barrier{ VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
			barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
			barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
			barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;	// the program
			barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
			VkDependencyInfo info{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
			info.memoryBarrierCount = 1;
			info.pMemoryBarriers = &barrier;
			functions().vkCmdPipelineBarrier2(commands, &info);
			list->end();
			device->submit(*list);
			device->waitIdle();

			const Bytes bytes(copy->allocation.mapped, copy->allocation.mapped + source->size);
			destroyBuffer(device->instance(), device->logicalDevice(), *memory, *copy);
			return bytes;
		}

		// The table is const only for its users: the instance of the test is not.
		Functions& functions() { return const_cast<Functions&>(device->instance().functions()); }

		// The members are destroyed from the last one: the memory goes before the device.
		std::vector<std::string> messages;
		std::unique_ptr<Device> device;
		std::unique_ptr<MemoryAllocator> memory;
	};

	// Makes the first buffer, then no more: the staging buffer is the second.
	PFN_vkCreateBuffer realCreateBuffer = nullptr;
	int buffersAsked = 0;

	VKAPI_ATTR VkResult VKAPI_CALL onlyOneBuffer(VkDevice device, const VkBufferCreateInfo* info, const VkAllocationCallbacks* allocator, VkBuffer* buffer)
	{
		return ++buffersAsked == 1 ? realCreateBuffer(device, info, allocator, buffer) : VK_ERROR_OUT_OF_HOST_MEMORY;
	}
}

TEST_F(VulkanUpload, ABufferHasItsFirstData)
{
	for (const BufferUsage usage : { BufferUsage::Vertex, BufferUsage::Index, BufferUsage::Storage }) {
		SCOPED_TRACE(static_cast<int>(usage));
		const Bytes data = numbered(4000);
		const BufferHandle buffer = [&] {
			Bytes copy = data;
			const BufferHandle created = create(copy, usage);
			std::fill(copy.begin(), copy.end(), std::byte{ 0xEE });	// it was copied at once
			return created;
		}();
		ASSERT_FALSE(buffer.isNull());
		EXPECT_EQ(read(buffer), data);
	}
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanUpload, ManyBuffersEachHaveTheirs)
{
	std::vector<BufferHandle> buffers;
	for (unsigned i = 0; i < 50; ++i)
		buffers.push_back(create(numbered(400 + i * 4, i)));
	for (unsigned i = 0; i < 50; ++i)
		ASSERT_EQ(read(buffers[i]), numbered(400 + i * 4, i)) << i;
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanUpload, ALargeBufferToo)
{
	const Bytes data = numbered(70 * 1024 * 1024);	// more than a block of memory
	EXPECT_TRUE(read(create(data)) == data);		// not EXPECT_EQ, which would print them
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanUpload, TheComputeQueueSeesTheDataWithoutAskingToWait)
{
	const Bytes data = numbered(1024 * 1024);
	EXPECT_TRUE(read(create(data, BufferUsage::Storage), QueueType::Compute) == data);
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanUpload, WritesAreMadeInOrder)
{
	Bytes expected = numbered(1000);
	const BufferHandle buffer = create(expected);
	const auto write = [&](std::size_t offset, const Bytes& bytes) {
		EXPECT_TRUE(device->writeBuffer(buffer, offset, bytes.data(), bytes.size()));
		std::copy(bytes.begin(), bytes.end(), expected.begin() + static_cast<std::ptrdiff_t>(offset));
	};
	write(300, numbered(200, 50));	// after the first data, in the same batch
	write(400, numbered(200, 90));	// over a part of the one before
	write(900, numbered(100, 20));	// up to the end
	EXPECT_TRUE(device->writeBuffer(buffer, 1000, nullptr, 0));	// nothing
	EXPECT_EQ(read(buffer), expected);

	write(0, numbered(1000, 33));	// later, in a batch of its own
	EXPECT_EQ(read(buffer), expected);
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanUpload, AWrongWriteIsLoggedAndChangesNothing)
{
	const Bytes data = numbered(100);
	const BufferHandle buffer = create(data);
	const BufferHandle storage = create(data, BufferUsage::Storage);
	const auto isRefused = [&](BufferHandle target, std::uint64_t offset, std::uint64_t size) {
		messages.clear();
		return !device->writeBuffer(target, offset, data.data(), size) && messages.size() == 1;
	};
	EXPECT_TRUE(isRefused(BufferHandle{}, 0, 10));
	EXPECT_TRUE(isRefused(storage, 0, 10));
	EXPECT_TRUE(isRefused(buffer, 0, 101));
	EXPECT_TRUE(isRefused(buffer, 91, 10));
	EXPECT_TRUE(isRefused(buffer, UINT64_MAX - 4, 10));	// the sum would come back to 5
	EXPECT_EQ(read(buffer), data);
}

TEST_F(VulkanUpload, WithoutAStagingBufferNothingIsLeft)
{
	realCreateBuffer = functions().vkCreateBuffer;
	buffersAsked = 0;
	functions().vkCreateBuffer = onlyOneBuffer;
	EXPECT_TRUE(create(numbered(100)).isNull());
	EXPECT_EQ(buffersAsked, 2);
	EXPECT_EQ(messages.size(), 2u);
	functions().vkCreateBuffer = realCreateBuffer;

	messages.clear();
	memory.reset();
	device.reset();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanUpload, ABufferDestroyedBeforeItsCopyIsSent)
{
	device->beginFrame();
	device->destroy(create(numbered(4000)));
	device->endFrame();
	device->waitIdle();
	device->destroy(create(numbered(4000)));	// and one that goes with the device
	memory.reset();
	device.reset();
	EXPECT_TRUE(messages.empty()) << messages.front();
}

TEST_F(VulkanUpload, TheStagingBuffersAreGivenBack)
{
	const std::optional<Buffer> target = makeBuffer(device->instance(), device->card(), device->logicalDevice(), *memory, 1024,
		VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Gpu);
	ASSERT_TRUE(target.has_value());
	lattice::vulkan::Queue& queue = device->queue(QueueType::Graphics);
	{
		Uploader uploader(device->instance(), device->card(), device->logicalDevice(), *memory);
		EXPECT_EQ(uploader.close(), VkCommandBuffer{ VK_NULL_HANDLE });	// nothing to copy
		uploader.releaseCompleted(0);

		const Bytes data = numbered(1024);
		std::uint64_t last = 0;
		for (int batch = 0; batch < 4; ++batch) {
			ASSERT_TRUE(uploader.upload(target->buffer, data.data(), data.size()));
			last = queue.execute(uploader.close());
			uploader.retire(last);
			EXPECT_EQ(uploader.retiredCount(), 1u);
			uploader.releaseCompleted(last - 1);
			EXPECT_EQ(uploader.retiredCount(), 1u);	// not done yet, as far as it knows
			queue.wait(last);
			uploader.releaseCompleted(queue.completedList());
			EXPECT_EQ(uploader.retiredCount(), 0u);
		}
		ASSERT_TRUE(uploader.upload(target->buffer, data.data(), data.size()));	// never sent
	}
	destroyBuffer(device->instance(), device->logicalDevice(), *memory, *target);
	memory.reset();	// would complain about a staging buffer left there
	EXPECT_TRUE(messages.empty()) << messages.front();
}
