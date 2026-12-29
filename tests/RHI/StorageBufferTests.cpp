#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "RHI/BufferStates.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Readback.h"
#include "Support/DeviceTest.h"

// ADR-0022, step 2: storage buffers, written and read by the CPU.
//
//   list.updateBuffer(buffer, offset, data, size)     buffer in CopyDest, and left in it
//   list.readBuffer(buffer, offset, size)             in CopySource
//
// A buffer is created in ShaderRead, and keeps its state from one list to the next (ADR-0027).
//
// These tests run on each backend.

namespace {
	using lattice::tests::DeviceTest;
	using lattice::Logger;
	using lattice::rhi::BufferDesc;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::BufferUsage;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;

	using Numbers = std::vector<std::uint32_t>;

	// first, first + 1, ...
	Numbers numbers(std::size_t count, std::uint32_t first)
	{
		Numbers result(count);
		std::iota(result.begin(), result.end(), first);
		return result;
	}

	std::uint32_t bytesOf(const Numbers& values)
	{
		return static_cast<std::uint32_t>(values.size() * sizeof(std::uint32_t));
	}

	class GpuStorageBuffer : public DeviceTest {
	protected:
		GpuStorageBuffer() { errorsAreFailures = false; }

		BufferHandle create(const Numbers& values, BufferUsage usage = BufferUsage::Storage)
		{
			BufferDesc desc;
			desc.usage = usage;
			desc.size = bytesOf(values);
			desc.stride = sizeof(std::uint32_t);
			desc.initialData = values.data();
			desc.name = "Test numbers";
			return device->createBuffer(desc);
		}

		// One frame with the commands of record().
		template<typename Record>
		void frame(Record record)
		{
			device->beginFrame();
			list->begin();
			record();
			list->end();
			device->submit(*list);
			device->endFrame();
		}

		// Waits for the copy, and gives its bytes as numbers.
		Numbers take(ReadbackHandle readback)
		{
			device->waitIdle();
			const std::optional<ReadbackData> data = device->takeReadback(readback);
			if (!data) {
				ADD_FAILURE() << "no data";
				return {};
			}
			EXPECT_EQ(data->format, Format::Unknown);
			EXPECT_EQ(data->width, data->pixels.size());
			EXPECT_EQ(data->height, 1u);
			Numbers result(data->pixels.size() / sizeof(std::uint32_t));
			std::memcpy(result.data(), data->pixels.data(), bytesOf(result));
			return result;
		}

		// buffer is in this state, and goes back to it.
		Numbers read(BufferHandle buffer, std::uint32_t offset, std::uint32_t size, ResourceState state = ResourceState::ShaderRead)
		{
			ReadbackHandle readback;
			frame([&] {
				list->barrier(buffer, state, ResourceState::CopySource);
				readback = list->readBuffer(buffer, offset, size);
				list->barrier(buffer, ResourceState::CopySource, state);
			});
			return take(readback);
		}

		// The one error logged since the last call; empty, and a failure, if there is not exactly one.
		std::string takeError()
		{
			Logger::getInstance().flush();
			EXPECT_EQ(errors.size(), 1u);
			const std::string error = errors.empty() ? std::string() : errors.front();
			errors.clear();
			return error;
		}
		void expectError(std::string_view text)
		{
			const std::string error = takeError();
			EXPECT_NE(error.find(text), std::string::npos) << error;
		}
		void expectNoError()
		{
			Logger::getInstance().flush();
			for (const std::string& error : errors)
				ADD_FAILURE() << error;
		}
	};
}

TEST_P(GpuStorageBuffer, GivesBackItsInitialData)
{
	const Numbers values = numbers(10, 100);
	const BufferHandle buffer = create(values);
	ASSERT_FALSE(buffer.isNull());
	EXPECT_EQ(read(buffer, 0, bytesOf(values)), values);
	expectNoError();
}

TEST_P(GpuStorageBuffer, OnlyThePartAskedForIsRead)
{
	const BufferHandle buffer = create(numbers(10, 100));
	EXPECT_EQ(read(buffer, 12, 8), (Numbers{ 103, 104 }));
	EXPECT_EQ(read(buffer, 36, 4), (Numbers{ 109 }));	// up to the last byte
	expectNoError();
}

TEST_P(GpuStorageBuffer, AnUpdateChangesOnlyItsPart)
{
	const BufferHandle buffer = create(numbers(6, 0));
	Numbers update{ 70, 80 };
	frame([&] {
		list->barrier(buffer, ResourceState::ShaderRead, ResourceState::CopyDest);
		list->updateBuffer(buffer, 8, update.data(), bytesOf(update));
		update = { 1, 1 };	// already copied
	});
	EXPECT_EQ(read(buffer, 0, 24, ResourceState::CopyDest), (Numbers{ 0, 1, 70, 80, 4, 5 }));
	expectNoError();
}

TEST_P(GpuStorageBuffer, UpdatesFollowEachOtherAndAreReadInTheSameList)
{
	const BufferHandle buffer = create(numbers(4, 0));
	const Numbers first{ 10, 11, 12 };
	const Numbers second{ 20, 21 };
	ReadbackHandle readback;
	frame([&] {
		list->barrier(buffer, ResourceState::ShaderRead, ResourceState::CopyDest);
		list->updateBuffer(buffer, 0, first.data(), bytesOf(first));
		list->barrier(buffer, ResourceState::CopyDest, ResourceState::CopyDest);
		list->updateBuffer(buffer, 4, second.data(), bytesOf(second));
		list->barrier(buffer, ResourceState::CopyDest, ResourceState::CopySource);
		readback = list->readBuffer(buffer, 0, 16);
	});
	EXPECT_EQ(take(readback), (Numbers{ 10, 20, 21, 3 }));
	expectNoError();
}

TEST_P(GpuStorageBuffer, AReadSeesOnlyTheCommandsBeforeIt)
{
	const BufferHandle buffer = create(numbers(2, 5));
	const Numbers update{ 50, 60 };
	ReadbackHandle before;
	ReadbackHandle after;
	frame([&] {
		list->barrier(buffer, ResourceState::ShaderRead, ResourceState::CopySource);
		before = list->readBuffer(buffer, 0, 8);
		list->barrier(buffer, ResourceState::CopySource, ResourceState::CopyDest);
		list->updateBuffer(buffer, 0, update.data(), bytesOf(update));
		list->barrier(buffer, ResourceState::CopyDest, ResourceState::CopySource);
		after = list->readBuffer(buffer, 0, 8);
	});
	EXPECT_EQ(take(before), (Numbers{ 5, 6 }));
	EXPECT_EQ(take(after), update);
	expectNoError();
}

TEST_P(GpuStorageBuffer, AnUpdateCanBeLargerThanAConstantBuffer)
{
	// 300 000 numbers, 1.2 MB: 19 pieces of at most 64 KiB, on two pages of the allocator.
	const BufferHandle buffer = create(Numbers(300'002, 7));
	const Numbers update = numbers(300'000, 1'000);
	frame([&] {
		list->barrier(buffer, ResourceState::ShaderRead, ResourceState::CopyDest);
		list->updateBuffer(buffer, 4, update.data(), bytesOf(update));
	});

	Numbers expected = update;
	expected.insert(expected.begin(), 7);
	expected.push_back(7);
	EXPECT_TRUE(read(buffer, 0, bytesOf(expected), ResourceState::CopyDest) == expected);	// not EXPECT_EQ: it would print them all
	expectNoError();
}

TEST_P(GpuStorageBuffer, AWrongDescriptionIsRefused)
{
	BufferDesc desc;
	desc.usage = BufferUsage::Storage;
	desc.size = 4104;
	for (const std::uint32_t stride : { 0u, 6u, 2052u }) {
		desc.stride = stride;
		EXPECT_TRUE(device->createBuffer(desc).isNull()) << stride;
		expectError("it must be a multiple of 4, from 4 to 2048");
	}
	desc.stride = 16;	// 256.5 elements
	EXPECT_TRUE(device->createBuffer(desc).isNull());
	expectError("not a whole number of elements");

	desc.stride = 2048;
	desc.size = 4096;
	EXPECT_FALSE(device->createBuffer(desc).isNull());
	expectNoError();
}

TEST_P(GpuStorageBuffer, AWrongUpdateDoesNothing)
{
	const Numbers values = numbers(4, 0);
	const BufferHandle buffer = create(values);
	const BufferHandle vertices = create(values, BufferUsage::Vertex);
	const Numbers update = numbers(8, 90);
	frame([&] {
		list->updateBuffer({}, 0, update.data(), 4);
		expectError("Update of a null or destroyed buffer");
		list->updateBuffer(vertices, 0, update.data(), 4);
		expectError("Update of a buffer that is not a storage buffer");
		list->updateBuffer(buffer, 0, nullptr, 4);
		expectError("from a null pointer");
		list->updateBuffer(buffer, 0, update.data(), 0);
		expectError("Update of 0 bytes");
		list->updateBuffer(buffer, 12, update.data(), 8);
		expectError("Update of 8 bytes at byte 12 of a buffer of 16 bytes");
		list->updateBuffer(buffer, 0xFFFFFFFCu, update.data(), 8);	// the sum wraps around to 4
		expectError("of a buffer of 16 bytes");
	});
	EXPECT_EQ(read(buffer, 0, 16), values);
	expectNoError();
}

TEST_P(GpuStorageBuffer, AWrongReadGivesANullHandle)
{
	const BufferHandle buffer = create(numbers(4, 0));
	const BufferHandle vertices = create(numbers(4, 0), BufferUsage::Vertex);
	frame([&] {
		EXPECT_TRUE(list->readBuffer({}, 0, 4).isNull());
		expectError("Read of a null or destroyed buffer");
		EXPECT_TRUE(list->readBuffer(vertices, 0, 4).isNull());
		expectError("Read of a buffer that is not a storage buffer");
		EXPECT_TRUE(list->readBuffer(buffer, 0, 0).isNull());
		expectError("Read of 0 bytes");
		EXPECT_TRUE(list->readBuffer(buffer, 4, 16).isNull());
		expectError("Read of 16 bytes at byte 4 of a buffer of 16 bytes");
	});
	expectNoError();
}

TEST_P(GpuStorageBuffer, ABarrierNeedsAStorageBuffer)
{
	const BufferHandle vertices = create(numbers(4, 0), BufferUsage::Vertex);
	frame([&] {
		list->barrier(BufferHandle{}, ResourceState::CopyDest, ResourceState::ShaderRead);
		expectError("Barrier on a null or destroyed buffer");
		list->barrier(vertices, ResourceState::CopyDest, ResourceState::ShaderRead);
		expectError("Barrier on a buffer that is not a storage buffer");
	});
}

TEST_P(GpuStorageBuffer, IsNotAVertexBuffer)
{
	frame([&] {
		list->setVertexBuffer(create(numbers(4, 0)));
		expectError("not a vertex buffer");
	});
}

TEST_P(GpuStorageBuffer, AReadIsTakenOnceAndOnlyWhenItIsDone)
{
	const Numbers values = numbers(16, 7);
	const BufferHandle buffer = create(values);
	device->beginFrame();
	list->begin();
	list->barrier(buffer, ResourceState::ShaderRead, ResourceState::CopySource);
	const ReadbackHandle readback = list->readBuffer(buffer, 0, 64);
	list->end();
	device->waitIdle();
	EXPECT_FALSE(device->takeReadback(readback).has_value());	// its list is not submitted
	device->submit(*list);
	device->endFrame();
	expectNoError();	// too early is not an error

	EXPECT_EQ(take(readback), values);
	EXPECT_FALSE(device->takeReadback(readback).has_value());
	expectError("already taken readback");
	EXPECT_FALSE(device->takeReadback({}).has_value());
	expectError("already taken readback");
	device->destroy(readback);	// ignored
	device->destroy(ReadbackHandle{});
	expectNoError();
}

TEST_P(GpuStorageBuffer, ADestroyedReadIsNotGiven)
{
	const BufferHandle buffer = create(numbers(16, 0));
	ReadbackHandle readback;
	frame([&] {
		list->barrier(buffer, ResourceState::ShaderRead, ResourceState::CopySource);
		readback = list->readBuffer(buffer, 0, 64);
		device->destroy(readback);	// before the list is submitted
		device->destroy(readback);	// twice: ignored
	});
	expectNoError();
	EXPECT_FALSE(device->takeReadback(readback).has_value());
	expectError("destroyed");
	device->waitIdle();
	expectNoError();
}

TEST_P(GpuStorageBuffer, EachFrameHasItsBytes)
{
	// Without waiting: the frames overlap, and must not write over the bytes of one another.
	constexpr std::uint32_t kFrames = 12;
	const BufferHandle buffer = create(numbers(1024, 0));
	std::vector<ReadbackHandle> readbacks;
	std::uint32_t taken = 0;
	const auto takeThoseReady = [&] {
		while (taken < readbacks.size()) {
			const std::optional<ReadbackData> data = device->takeReadback(readbacks[taken]);
			if (!data)
				return;
			Numbers found(1024);
			ASSERT_EQ(data->pixels.size(), bytesOf(found));
			std::memcpy(found.data(), data->pixels.data(), bytesOf(found));
			EXPECT_EQ(found, numbers(1024, taken * 1000)) << "frame " << taken;
			++taken;
		}
	};
	for (std::uint32_t i = 0; i < kFrames; ++i) {
		frame([&] {
			const Numbers values = numbers(1024, i * 1000);
			list->barrier(buffer, i == 0 ? ResourceState::ShaderRead : ResourceState::CopySource, ResourceState::CopyDest);
			list->updateBuffer(buffer, 0, values.data(), bytesOf(values));
			list->barrier(buffer, ResourceState::CopyDest, ResourceState::CopySource);
			readbacks.push_back(list->readBuffer(buffer, 0, bytesOf(values)));
		});
		takeThoseReady();
	}
	// beginFrame() waits for the frame kFramesInFlight before: they come by themselves.
	EXPECT_GE(taken, kFrames - lattice::rhi::kFramesInFlight - 1);
	device->waitIdle();
	takeThoseReady();
	EXPECT_EQ(taken, kFrames);
	expectNoError();
}

TEST_P(GpuStorageBuffer, AListOfTheComputeQueueCopiesToo)
{
	const Numbers values = numbers(64, 10);
	const BufferHandle buffer = create(numbers(64, 0));
	const std::unique_ptr<lattice::rhi::CommandList> computes = device->createCommandList(lattice::rhi::QueueType::Compute);
	ASSERT_NE(computes, nullptr);

	device->beginFrame();
	list->begin();
	list->barrier(buffer, ResourceState::ShaderRead, ResourceState::CopyDest);	// only a graphics list knows ShaderRead
	list->end();
	const lattice::rhi::SyncPoint ready = device->submit(*list);
	computes->begin();
	computes->barrier(buffer, ResourceState::CopyDest, ResourceState::ShaderRead);
	expectError("a command list of the compute queue cannot use the ShaderRead state");
	computes->updateBuffer(buffer, 0, values.data(), bytesOf(values));
	computes->barrier(buffer, ResourceState::CopyDest, ResourceState::CopySource);
	const ReadbackHandle readback = computes->readBuffer(buffer, 0, bytesOf(values));
	computes->end();
	device->submit(*computes, { ready });
	device->endFrame();
	EXPECT_EQ(take(readback), values);
	expectNoError();
}

TEST_P(GpuStorageBuffer, AMissingBarrierIsAnErrorInDebug)
{
	if constexpr (!lattice::rhi::kChecksStates)
		GTEST_SKIP() << "only Debug builds check the states";
	const BufferHandle buffer = create(numbers(4, 0));
	const Numbers update = numbers(4, 9);
	allowMessage("RESOURCE_STATE_COPY_SOURCE");	// the debug layer of D3D12 sees the second one too
	frame([&] { list->updateBuffer(buffer, 0, update.data(), 16); });
	expectError("Wrong or missing barrier on buffer \"Test numbers\"");
	frame([&] {
		list->barrier(buffer, ResourceState::ShaderRead, ResourceState::CopyDest);
		list->updateBuffer(buffer, 0, update.data(), 16);
		device->destroy(list->readBuffer(buffer, 0, 16));
	});
	expectError("Missing barrier on buffer \"Test numbers\"");
}

TEST_P(GpuStorageBuffer, TheValidationLayerHasNothingToSay)
{
	// DeviceTest::TearDown() fails on its messages.
	const BufferHandle buffer = create(numbers(64, 0));
	const Numbers update = numbers(8, 40);
	for (int i = 0; i < 4; ++i) {
		ReadbackHandle readback;
		frame([&] {
			// The next frames find it as the one before left it.
			list->barrier(buffer, i == 0 ? ResourceState::ShaderRead : ResourceState::CopySource, ResourceState::CopyDest);
			list->updateBuffer(buffer, 0, update.data(), bytesOf(update));
			list->barrier(buffer, ResourceState::CopyDest, ResourceState::CopyDest);
			list->updateBuffer(buffer, 16, update.data(), bytesOf(update));
			list->barrier(buffer, ResourceState::CopyDest, ResourceState::ShaderWrite);
			list->barrier(buffer, ResourceState::ShaderWrite, ResourceState::ShaderWrite);
			list->barrier(buffer, ResourceState::ShaderWrite, ResourceState::ShaderRead);
			list->barrier(buffer, ResourceState::ShaderRead, ResourceState::CopySource);
			readback = list->readBuffer(buffer, 0, 256);
		});
		if (i % 2 == 0)
			device->destroy(readback);
		else
			take(readback);
	}
	device->destroy(buffer);
	device->waitIdle();
	expectNoError();
}

LATTICE_TEST_ON_STARTED_BACKENDS(GpuStorageBuffer);
