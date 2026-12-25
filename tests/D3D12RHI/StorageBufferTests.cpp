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

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Readback.h"

// ADR-0022, step 2: storage buffers, written and read by the CPU.
//
//   list.updateBuffer(buffer, offset, data, size)     buffer in Common, and left in it
//   list.readBuffer(buffer, offset, size)             in CopySource, or not used yet in the list
//
// These tests need a GPU that runs Direct3D 12; on a machine without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::BufferDesc;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::BufferUsage;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;

	using Numbers = std::vector<std::uint32_t>;

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category category, std::string_view msg, std::string_view) override
		{
			if (category == Category::Renderer && level >= Level::Error)
				_errors.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
	};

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

	class D3D12StorageBuffer : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));

			device = lattice::d3d12::Device::create();
			if (device == nullptr)
				GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);
		}

		void TearDown() override
		{
			if (device != nullptr)
				device->waitIdle();
			list.reset();
			device.reset();

			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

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

		Numbers read(BufferHandle buffer, std::uint32_t offset, std::uint32_t size)
		{
			ReadbackHandle readback;
			frame([&] { readback = list->readBuffer(buffer, offset, size); });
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

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
	private:
		Level _previousLevel = Level::Info;
	};
}

TEST_F(D3D12StorageBuffer, GivesBackItsInitialData)
{
	const Numbers values = numbers(10, 100);
	const BufferHandle buffer = create(values);
	ASSERT_FALSE(buffer.isNull());
	EXPECT_EQ(read(buffer, 0, bytesOf(values)), values);
	expectNoError();
}

TEST_F(D3D12StorageBuffer, OnlyThePartAskedForIsRead)
{
	const BufferHandle buffer = create(numbers(10, 100));
	EXPECT_EQ(read(buffer, 12, 8), (Numbers{ 103, 104 }));
	EXPECT_EQ(read(buffer, 36, 4), (Numbers{ 109 }));	// up to the last byte
	expectNoError();
}

TEST_F(D3D12StorageBuffer, AnUpdateChangesOnlyItsPart)
{
	const BufferHandle buffer = create(numbers(6, 0));
	Numbers update{ 70, 80 };
	frame([&] {
		list->updateBuffer(buffer, 8, update.data(), bytesOf(update));
		update = { 1, 1 };	// already copied
	});
	EXPECT_EQ(read(buffer, 0, 24), (Numbers{ 0, 1, 70, 80, 4, 5 }));
	expectNoError();
}

TEST_F(D3D12StorageBuffer, UpdatesFollowEachOtherAndAreReadInTheSameList)
{
	const BufferHandle buffer = create(numbers(4, 0));
	const Numbers first{ 10, 11, 12 };
	const Numbers second{ 20, 21 };
	ReadbackHandle readback;
	frame([&] {
		list->updateBuffer(buffer, 0, first.data(), bytesOf(first));
		list->updateBuffer(buffer, 4, second.data(), bytesOf(second));
		readback = list->readBuffer(buffer, 0, 16);
	});
	EXPECT_EQ(take(readback), (Numbers{ 10, 20, 21, 3 }));
	expectNoError();
}

TEST_F(D3D12StorageBuffer, AReadSeesOnlyTheCommandsBeforeIt)
{
	const BufferHandle buffer = create(numbers(2, 5));
	const Numbers update{ 50, 60 };
	ReadbackHandle before;
	ReadbackHandle after;
	frame([&] {
		before = list->readBuffer(buffer, 0, 8);
		list->barrier(buffer, ResourceState::CopySource, ResourceState::Common);
		list->updateBuffer(buffer, 0, update.data(), bytesOf(update));
		after = list->readBuffer(buffer, 0, 8);
	});
	EXPECT_EQ(take(before), (Numbers{ 5, 6 }));
	EXPECT_EQ(take(after), update);
	expectNoError();
}

TEST_F(D3D12StorageBuffer, AnUpdateCanBeLargerThanAConstantBuffer)
{
	// 300 000 numbers, 1.2 MB: 19 pieces of at most 64 KiB, on two pages of the allocator.
	const BufferHandle buffer = create(Numbers(300'002, 7));
	const Numbers update = numbers(300'000, 1'000);
	frame([&] { list->updateBuffer(buffer, 4, update.data(), bytesOf(update)); });

	Numbers expected = update;
	expected.insert(expected.begin(), 7);
	expected.push_back(7);
	EXPECT_TRUE(read(buffer, 0, bytesOf(expected)) == expected);	// not EXPECT_EQ: it would print them all
	expectNoError();
}

TEST_F(D3D12StorageBuffer, AWrongDescriptionIsRefused)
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

TEST_F(D3D12StorageBuffer, AWrongUpdateDoesNothing)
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

TEST_F(D3D12StorageBuffer, AWrongReadGivesANullHandle)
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

TEST_F(D3D12StorageBuffer, ABarrierNeedsAStorageBuffer)
{
	const BufferHandle vertices = create(numbers(4, 0), BufferUsage::Vertex);
	frame([&] {
		list->barrier(BufferHandle{}, ResourceState::Common, ResourceState::ShaderRead);
		expectError("Barrier on a null or destroyed buffer");
		list->barrier(vertices, ResourceState::Common, ResourceState::ShaderRead);
		expectError("Barrier on a buffer that is not a storage buffer");
		list->setVertexBuffer(create(numbers(4, 0)));
		expectError("not a vertex buffer");
	});
}

TEST_F(D3D12StorageBuffer, TheDebugLayerHasNothingToSay)
{
	Microsoft::WRL::ComPtr<ID3D12InfoQueue> messages;
	if (FAILED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&messages))))
		GTEST_SKIP() << "no D3D12 debug layer";

	messages->ClearStoredMessages();
	const BufferHandle buffer = create(numbers(64, 0));
	const Numbers update = numbers(8, 40);
	for (int i = 0; i < 4; ++i) {
		ReadbackHandle readback;
		frame([&] {
			list->updateBuffer(buffer, 0, update.data(), bytesOf(update));
			list->updateBuffer(buffer, 16, update.data(), bytesOf(update));
			list->barrier(buffer, ResourceState::Common, ResourceState::ShaderWrite);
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

	for (UINT64 i = 0; i < messages->GetNumStoredMessages(); ++i) {
		SIZE_T length = 0;
		messages->GetMessage(i, nullptr, &length);
		std::vector<std::byte> storage(length);
		D3D12_MESSAGE* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
		messages->GetMessage(i, message, &length);
		if (message->Severity <= D3D12_MESSAGE_SEVERITY_WARNING)
			ADD_FAILURE() << message->pDescription;
	}
	expectNoError();
}
