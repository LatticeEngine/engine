#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
#include "D3D12/Queue.h"
#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"

// ADR-0022, step 5: the two queues of the GPU, how to know where it is in their work, and how one waits
// for the other. To be sure of what waits, some tests stop a queue until the CPU lets it go. The debug
// layer must have nothing to say about any of them. They need a GPU that runs Direct3D 12; without one
// (CI), they are skipped. What needs no stopped queue is tested on each backend, in tests/RHI.

namespace {
	using lattice::Logger;
	using lattice::d3d12::Queue;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::BufferDesc;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::BufferUsage;
	using lattice::rhi::CommandList;
	using lattice::rhi::ComputePipelineDesc;
	using lattice::rhi::ComputePipelineHandle;
	using lattice::rhi::DispatchArguments;
	using lattice::rhi::Format;
	using lattice::rhi::QueueType;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::SyncPoint;
	using lattice::rhi::TextureDesc;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::TextureUsage;
	using Microsoft::WRL::ComPtr;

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

	ShaderBytecode load(std::string_view name, ShaderStage stage)
	{
		std::optional<ShaderBytecode> shader = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, name, stage);
		return shader ? std::move(*shader) : ShaderBytecode{};
	}

	class D3D12Queue : public ::testing::Test {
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
			// Missing in Release: the messages are then not checked.
			if (SUCCEEDED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&_messages))))
				_messages->ClearStoredMessages();
			draws = device->createCommandList();
			computes = device->createCommandList(QueueType::Compute);
			ASSERT_TRUE(draws != nullptr && computes != nullptr);
		}
		void TearDown() override
		{
			if (device != nullptr) {
				release();	// or waitIdle() would never return
				device->waitIdle();
				Logger::getInstance().flush();
				for (const std::string& error : errors)
					ADD_FAILURE() << error;
				expectNoDebugMessage();
			}
			_messages.Reset();
			_gate.Reset();
			draws.reset();
			computes.reset();
			device.reset();
			Logger::getInstance().clearSinks();
			Logger::getInstance().setMinLevel(_previousLevel);
		}

		// A closed list with nothing in it. Its allocator is kept until the end of the test. One per
		// execute(): D3D12 refuses to send a list again before the GPU is done with it.
		ComPtr<ID3D12GraphicsCommandList> emptyList(D3D12_COMMAND_LIST_TYPE type)
		{
			ComPtr<ID3D12GraphicsCommandList> list;
			EXPECT_TRUE(SUCCEEDED(device->nativeDevice().CreateCommandAllocator(type, IID_PPV_ARGS(&_allocators.emplace_back()))));
			EXPECT_TRUE(SUCCEEDED(device->nativeDevice().CreateCommandList(0, type, _allocators.back().Get(), nullptr, IID_PPV_ARGS(&list))));
			list->Close();
			return list;
		}

		void expectNoDebugMessage()
		{
			if (!_messages)
				return;
			for (UINT64 i = 0; i < _messages->GetNumStoredMessages(); ++i) {
				SIZE_T length = 0;
				_messages->GetMessage(i, nullptr, &length);
				std::vector<std::byte> storage(length);
				auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
				_messages->GetMessage(i, message, &length);
				if (message->Severity <= D3D12_MESSAGE_SEVERITY_WARNING)
					ADD_FAILURE() << message->pDescription;
			}
		}

		ComputePipelineHandle createPipeline(std::string_view name)
		{
			const ShaderBytecode shader = load(name, ShaderStage::Compute);
			ComputePipelineDesc desc;
			desc.computeShader = &shader;
			desc.name = name;
			return device->createComputePipeline(desc);
		}

		std::vector<std::byte> takeBytes(ReadbackHandle readback)
		{
			device->waitIdle();
			std::optional<ReadbackData> data = device->takeReadback(readback);
			if (!data) {
				ADD_FAILURE() << "no data";
				return {};
			}
			return std::move(data->pixels);
		}
		Numbers take(ReadbackHandle readback)
		{
			const std::vector<std::byte> bytes = takeBytes(readback);
			Numbers result(bytes.size() / 4);
			std::memcpy(result.data(), bytes.data(), result.size() * 4);
			return result;
		}

		// The one error logged since the last call has this text.
		void expectError(std::string_view text)
		{
			Logger::getInstance().flush();
			EXPECT_EQ(errors.size(), 1u);
			const std::string error = errors.empty() ? std::string() : errors.front();
			errors.clear();
			EXPECT_NE(error.find(text), std::string::npos) << error;
		}

		BufferHandle buffer(const Numbers& values)
		{
			BufferDesc desc;
			desc.usage = BufferUsage::Storage;
			desc.size = values.size() * 4;
			desc.stride = 4;
			desc.initialData = values.data();
			desc.name = "Test numbers";
			return device->createBuffer(desc);
		}

		// Puts buffer in state with a list of the graphics queue, and waits: the compute one cannot take a
		// buffer out of ShaderRead (ADR-0027, section 2).
		void prepare(BufferHandle buffer, ResourceState state)
		{
			device->beginFrame();
			draws->begin();
			draws->barrier(buffer, ResourceState::ShaderRead, state);
			draws->end();
			device->submit(*draws);
			device->endFrame();
			device->waitIdle();
		}

		// Records result = result * factor + input in list.
		void accumulate(CommandList& list, BufferHandle input, BufferHandle result, std::uint32_t factor, std::uint32_t count = 1)
		{
			if (_accumulate.isNull())
				_accumulate = createPipeline("Accumulate");
			list.setComputePipeline(_accumulate);
			list.setConstants(0, std::array<std::uint32_t, 4>{ factor, count });
			list.setBuffer(0, input);
			list.setStorageBuffer(0, result);
			list.dispatch((count + 63) / 64);
		}

		// The lists sent to this queue from now on do not start before release().
		void hold(QueueType queue)
		{
			ASSERT_TRUE(SUCCEEDED(device->nativeDevice().CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&_gate))));
			ASSERT_TRUE(SUCCEEDED(device->queue(queue).native().Wait(_gate.Get(), 1)));
		}
		void release()
		{
			if (_gate)
				_gate->Signal(1);
		}
		// Whether a queue finishes the frame in this time. Never blocks, unlike waitForFrame().
		bool finishes(QueueType queue, std::uint64_t frame, std::chrono::milliseconds most)
		{
			const auto end = std::chrono::steady_clock::now() + most;
			while (device->queue(queue).completedFrame() < frame) {
				if (std::chrono::steady_clock::now() > end)
					return false;
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			return true;
		}

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<CommandList> draws;		// for the graphics queue
		std::unique_ptr<CommandList> computes;	// for the compute queue
	private:
		ComPtr<ID3D12InfoQueue> _messages;
		ComPtr<ID3D12Fence> _gate;
		ComputePipelineHandle _accumulate;
		std::vector<ComPtr<ID3D12CommandAllocator>> _allocators;
		Level _previousLevel = Level::Info;
	};
}

TEST_F(D3D12Queue, IsEmptyUntilCreated)
{
	Queue queue;
	EXPECT_FALSE(queue.isCreated());
	ASSERT_TRUE(queue.create(device->nativeDevice(), D3D12_COMMAND_LIST_TYPE_DIRECT, L"Test queue"));
	EXPECT_TRUE(queue.isCreated());
	EXPECT_EQ(queue.native().GetDesc().Type, D3D12_COMMAND_LIST_TYPE_DIRECT);
	EXPECT_EQ(queue.completedFrame(), 0u);
	queue.waitForFrame(0);	// returns at once
}

TEST_F(D3D12Queue, AListDoesNotEndTheFrame)
{
	// What the frame destroyed must outlive all its lists, not only the first.
	Queue queue;
	ASSERT_TRUE(queue.create(device->nativeDevice(), D3D12_COMMAND_LIST_TYPE_COMPUTE, L"Test queue"));
	std::array<ComPtr<ID3D12GraphicsCommandList>, 3> lists;
	for (ComPtr<ID3D12GraphicsCommandList>& list : lists)
		list = emptyList(D3D12_COMMAND_LIST_TYPE_COMPUTE);

	ASSERT_TRUE(queue.endFrame(1));
	queue.waitForFrame(1);
	for (std::uint64_t i = 0; i < lists.size(); ++i)
		EXPECT_EQ(queue.execute(*lists[i].Get()), i + 1);
	EXPECT_EQ(queue.completedFrame(), 1u);

	ASSERT_TRUE(queue.endFrame(2));
	queue.waitForFrame(2);
	EXPECT_EQ(queue.completedFrame(), 2u);
}

// --- One waits for the other ---

TEST_F(D3D12Queue, TheTwoQueuesDoNotWaitByThemselves)
{
	hold(QueueType::Compute);
	device->beginFrame();
	computes->begin();
	computes->end();
	draws->begin();
	draws->end();
	device->submit(*computes);
	device->submit(*draws);
	device->endFrame();
	EXPECT_TRUE(finishes(QueueType::Graphics, 1, std::chrono::seconds(5)));
	EXPECT_EQ(device->queue(QueueType::Compute).completedFrame(), 0u);
	release();
	EXPECT_TRUE(finishes(QueueType::Compute, 1, std::chrono::seconds(5)));
}

TEST_F(D3D12Queue, AListWaitsForTheOnesItIsGiven)
{
	for (const QueueType held : { QueueType::Compute, QueueType::Graphics }) {
		const bool computeFirst = held == QueueType::Compute;
		CommandList& first = computeFirst ? *computes : *draws;
		CommandList& second = computeFirst ? *draws : *computes;
		const QueueType waiting = computeFirst ? QueueType::Graphics : QueueType::Compute;
		const std::uint64_t frame = device->queue(held).completedFrame() + 1;

		hold(held);
		device->beginFrame();
		first.begin();
		first.end();
		second.begin();
		second.end();
		const SyncPoint point = device->submit(first);
		device->submit(second, { SyncPoint{}, point });
		device->endFrame();
		EXPECT_FALSE(finishes(waiting, frame, std::chrono::milliseconds(100)));
		release();
		EXPECT_TRUE(finishes(waiting, frame, std::chrono::seconds(5)));
		device->waitIdle();
	}
}

TEST_F(D3D12Queue, AComputeListWaitsForTheNewResources)
{
	// Their copies are on the graphics queue, which is stopped: the compute one must stop too.
	const BufferHandle result = buffer({ 1 });
	prepare(result, ResourceState::ShaderWrite);
	const std::uint64_t frame = device->queue(QueueType::Compute).completedFrame() + 1;
	hold(QueueType::Graphics);
	const BufferHandle input = buffer({ 4 });
	device->beginFrame();
	computes->begin();
	accumulate(*computes, input, result, 1);
	computes->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
	const ReadbackHandle readback = computes->readBuffer(result, 0, 4);
	computes->end();
	device->submit(*computes);
	device->endFrame();
	EXPECT_FALSE(finishes(QueueType::Compute, frame, std::chrono::milliseconds(100)));
	release();
	EXPECT_EQ(take(readback), (Numbers{ 5 }));
}

TEST_F(D3D12Queue, AListCannotWaitForOneNeverSubmitted)
{
	device->beginFrame();
	draws->begin();
	draws->end();
	device->submit(*draws, { SyncPoint{ QueueType::Compute, 1 } });
	expectError("cannot wait for list 1 of the compute queue: only 0 were submitted");
	device->endFrame();
	EXPECT_TRUE(finishes(QueueType::Graphics, 1, std::chrono::seconds(5)));	// it ran anyway
}

TEST_F(D3D12Queue, AListOfTheSameQueueIsNotWaitedFor)
{
	const std::unique_ptr<CommandList> other = device->createCommandList(QueueType::Compute);
	device->beginFrame();
	computes->begin();
	computes->end();
	other->begin();
	other->end();
	device->submit(*other, { device->submit(*computes) });
	device->endFrame();
	EXPECT_TRUE(finishes(QueueType::Compute, 1, std::chrono::seconds(5)));
}

// --- What the compute queue still uses ---

TEST_F(D3D12Queue, ADestroyedBufferOutlivesBothQueues)
{
	const BufferHandle input = buffer({ 5 });
	const BufferHandle result = buffer({ 1 });
	prepare(result, ResourceState::ShaderWrite);	// it waits: the copies are done
	const std::uint64_t frame = device->queue(QueueType::Graphics).completedFrame() + 1;

	hold(QueueType::Compute);
	device->beginFrame();
	computes->begin();
	accumulate(*computes, input, result, 1);
	computes->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
	const ReadbackHandle readback = computes->readBuffer(result, 0, 4);
	computes->end();
	device->submit(*computes);
	device->destroy(input);
	device->endFrame();

	// The next frame begins while the graphics queue is done, and the compute one has not started.
	ASSERT_TRUE(finishes(QueueType::Graphics, frame, std::chrono::seconds(5)));
	device->beginFrame();
	EXPECT_NE(device->buffer(input), nullptr);
	EXPECT_FALSE(device->takeReadback(readback).has_value());
	device->endFrame();

	release();
	EXPECT_EQ(take(readback), (Numbers{ 6 }));
	EXPECT_EQ(device->buffer(input), nullptr);
}
