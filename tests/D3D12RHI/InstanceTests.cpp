#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"

// ADR-0022, step 4: several instances in a draw, and draws and dispatches whose numbers come from a
// buffer. The target is 8 pixels in a row; an instance fills the one its number says, with a red of 10
// for the first, 20 for the second... The debug layer must have nothing to say about any of these
// tests. They need a GPU that runs Direct3D 12; without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::BufferDesc;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::BufferUsage;
	using lattice::rhi::ComputePipelineDesc;
	using lattice::rhi::ComputePipelineHandle;
	using lattice::rhi::DispatchArguments;
	using lattice::rhi::DrawIndexedArguments;
	using lattice::rhi::Format;
	using lattice::rhi::PipelineDesc;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::TextureDesc;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::VertexAttribute;

	using Numbers = std::vector<std::uint32_t>;
	using Reds = std::vector<int>;	// of the 8 pixels

	struct Corner {
		float x, y;
	};
	constexpr std::uint32_t kFirstIndex = 3;	// of the square, in the index buffer
	constexpr std::int32_t kSecondSquare = 5;	// its other copy, in the vertex buffer

	const std::array<VertexAttribute, 2> kLayout{ {
		{ "POSITION", Format::RG32Float, 0 },
		{ "COLUMN", Format::R32Uint, 0, true },
	} };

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

	class D3D12Instance : public ::testing::Test {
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
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);

			TextureDesc desc;
			desc.usage = lattice::rhi::TextureUsage::RenderTarget;
			desc.format = Format::RGBA8Unorm;
			desc.width = 8;
			desc.height = 1;
			target = device->createTexture(desc);
			columns = device->createPipeline(describeColumns());
			ASSERT_FALSE(target.isNull() || columns.isNull());

			// The first 3 indices draw nothing, one corner three times, and the next 6 the whole square. The
			// square is there twice, with a vertex far away between the two.
			const std::array<Corner, 9> corners{ { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 }, { 50, 50 }, { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } } };
			const std::array<std::uint16_t, 9> cornerIndices{ 0, 0, 0, 0, 1, 2, 0, 2, 3 };
			vertices = createBuffer(BufferUsage::Vertex, corners.data(), sizeof(corners), sizeof(Corner));
			indices = createBuffer(BufferUsage::Index, cornerIndices.data(), sizeof(cornerIndices), 2);
		}

		void TearDown() override
		{
			if (device != nullptr) {
				device->waitIdle();
				Logger::getInstance().flush();
				for (const std::string& error : errors)
					ADD_FAILURE() << error;
				expectNoDebugMessage();
			}
			_messages.Reset();
			list.reset();
			device.reset();

			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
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

		PipelineDesc describeColumns()
		{
			vertexShader = load("Columns", ShaderStage::Vertex);
			pixelShader = load("Columns", ShaderStage::Pixel);
			PipelineDesc desc;
			desc.vertexShader = &vertexShader;
			desc.pixelShader = &pixelShader;
			desc.vertexAttributes = kLayout;
			desc.vertexStride = sizeof(Corner);
			desc.instanceStride = sizeof(std::uint32_t);
			desc.renderTargetFormat = Format::RGBA8Unorm;
			desc.name = "Columns";
			return desc;
		}

		BufferHandle createBuffer(BufferUsage usage, const void* data, std::size_t size, std::uint32_t stride)
		{
			BufferDesc desc;
			desc.usage = usage;
			desc.size = size;
			desc.stride = stride;
			desc.initialData = data;
			return device->createBuffer(desc);
		}
		BufferHandle numbers(const Numbers& values, BufferUsage usage = BufferUsage::Storage)
		{
			return createBuffer(usage, values.data(), values.size() * 4, 4);
		}
		BufferHandle draws(const std::vector<DrawIndexedArguments>& values)
		{
			return createBuffer(BufferUsage::Storage, values.data(), values.size() * sizeof(DrawIndexedArguments), sizeof(DrawIndexedArguments));
		}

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

		// Everything a draw needs but the instance buffer, on a black target.
		void setAll()
		{
			list->clearRenderTarget(target, { 0, 0, 0, 1 });
			list->setRenderTarget(target);
			list->setViewport({ 0, 0, 8, 1 });
			list->setScissor({ 0, 0, 8, 1 });
			list->setPipeline(columns);
			list->setVertexBuffer(vertices);
			list->setIndexBuffer(indices);
		}
		// The pixels a frame leaves with what record() draws after setAll().
		template<typename Record>
		Reds drawn(Record record)
		{
			ReadbackHandle readback;
			frame([&] {
				setAll();
				record();
				list->barrier(target, ResourceState::RenderTarget, ResourceState::CopySource);
				readback = list->readTexture(target);
				list->barrier(target, ResourceState::CopySource, ResourceState::RenderTarget);
			});
			const std::vector<std::byte> bytes = takeBytes(readback);
			Reds reds;
			for (std::size_t i = 0; i < bytes.size(); i += 4)
				reds.push_back(std::to_integer<int>(bytes[i]));
			return reds;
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

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
		ShaderBytecode vertexShader, pixelShader;
		TextureHandle target;
		PipelineHandle columns;
		BufferHandle vertices, indices;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel = Level::Info;
	};

	const Reds kNothing(8, 0);
}

// --- Instances ---

TEST_F(D3D12Instance, OneDrawMakesSeveral)
{
	const BufferHandle instances = numbers({ 1, 4, 6 }, BufferUsage::Vertex);
	EXPECT_EQ(drawn([&] {
		list->setInstanceBuffer(instances);
		list->drawIndexed(6, kFirstIndex, 0, 3);
	}), (Reds{ 0, 20, 0, 0, 50, 0, 70, 0 }));
}

TEST_F(D3D12Instance, TheyStartAtFirstInstance)
{
	const BufferHandle instances = numbers({ 0, 1, 2, 3, 4 });
	EXPECT_EQ(drawn([&] {
		list->setInstanceBuffer(instances);
		list->drawIndexed(6, kFirstIndex, kSecondSquare, 2, 3);	// the last two
	}), (Reds{ 0, 0, 0, 40, 50, 0, 0, 0 }));
}

TEST_F(D3D12Instance, OneInstanceIsTheDefault)
{
	const BufferHandle instances = numbers({ 2, 5 });
	EXPECT_EQ(drawn([&] {
		list->setInstanceBuffer(instances);
		list->drawIndexed(6, kFirstIndex);
	}), (Reds{ 0, 0, 30, 0, 0, 0, 0, 0 }));
}

TEST_F(D3D12Instance, NoInstanceDrawsNothing)
{
	const BufferHandle instances = numbers({ 2 });
	EXPECT_EQ(drawn([&] {
		list->setInstanceBuffer(instances);
		list->drawIndexed(6, kFirstIndex, 0, 0);
	}), kNothing);
}

TEST_F(D3D12Instance, ADrawChecksItsInstances)
{
	const BufferHandle instances = numbers({ 1, 2, 3 });
	const BufferHandle pairs = createBuffer(BufferUsage::Vertex, Numbers(4).data(), 16, 8);
	EXPECT_EQ(drawn([&] {
		list->drawIndexed(6, kFirstIndex);
		expectError("reads an instance buffer, and no setInstanceBuffer set it");
		list->draw(3);
		expectError("no setInstanceBuffer set it");
		list->setInstanceBuffer(pairs);
		list->drawIndexed(6, kFirstIndex);
		expectError("an instance is 4 bytes for the pipeline, and 8 in the instance buffer");
		list->setInstanceBuffer(instances);
		list->drawIndexed(6, kFirstIndex, 0, 3, 1);
		expectError("3 instances from instance 1, the instance buffer has only 3");
		list->drawIndexed(6, kFirstIndex, 0, 2, 0xFFFFFFFFu);	// the sum wraps around to 1
		expectError("2 instances from instance 4294967295");
	}), kNothing);
}

TEST_F(D3D12Instance, AWrongInstanceBufferIsNotSet)
{
	frame([&] {
		list->setInstanceBuffer({});
		expectError("null or destroyed instance buffer");
		list->setInstanceBuffer(indices);
		expectError("not a vertex or storage buffer");
	});
}

TEST_F(D3D12Instance, ANewListForgetsTheInstances)
{
	const BufferHandle instances = numbers({ 1 });
	frame([&] { list->setInstanceBuffer(instances); });
	EXPECT_EQ(drawn([&] {
		list->drawIndexed(6, kFirstIndex);
		expectError("no setInstanceBuffer set it");
	}), kNothing);
}

TEST_F(D3D12Instance, APipelineNeedsTheSizeOfAnInstance)
{
	PipelineDesc desc = describeColumns();
	desc.instanceStride = 0;
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	expectError("COLUMN is read once per instance, and instanceStride is 0");
}

// --- Indirect draws ---

TEST_F(D3D12Instance, ABufferSaysWhatToDraw)
{
	const BufferHandle instances = numbers({ 0, 1, 2, 3, 4, 5, 6, 7 });
	const BufferHandle arguments = draws({
		{ 6, 2, kFirstIndex, 0, 0 },				// 0 and 1
		{ 6, 1, kFirstIndex, kSecondSquare, 4 },	// 4
		{ 6, 0, kFirstIndex, 0, 5 },				// nothing
		{ 3, 1, 0, 0, 6 },							// nothing: the empty triangle
		{ 6, 1, kFirstIndex, 0, 7 },				// 7
	});
	EXPECT_EQ(drawn([&] {
		list->setInstanceBuffer(instances);
		list->drawIndexedIndirect(arguments, 0, 5);
	}), (Reds{ 10, 20, 0, 0, 50, 0, 0, 80 }));
	EXPECT_EQ(drawn([&] {
		list->setInstanceBuffer(instances);
		list->drawIndexedIndirect(arguments, 20, 1);	// the second only
	}), (Reds{ 0, 0, 0, 0, 50, 0, 0, 0 }));
}

TEST_F(D3D12Instance, AnotherBufferSaysHowMany)
{
	const BufferHandle instances = numbers({ 0, 1, 2 });
	const BufferHandle arguments = draws({ { 6, 1, kFirstIndex, 0, 0 }, { 6, 1, kFirstIndex, 0, 1 }, { 6, 1, kFirstIndex, 0, 2 } });
	const BufferHandle counts = numbers({ 0, 2, 100 });
	const std::array<Reds, 3> expected{ {
		kNothing,
		{ 10, 20, 0, 0, 0, 0, 0, 0 },
		{ 10, 20, 30, 0, 0, 0, 0, 0 },	// maxDraws, not 100
	} };
	for (std::uint32_t i = 0; i < 3; ++i) {
		EXPECT_EQ(drawn([&] {
			list->setInstanceBuffer(instances);
			list->drawIndexedIndirect(arguments, 0, 3, counts, i * 4);
		}), expected[i]) << i;
	}
}

TEST_F(D3D12Instance, AComputeShaderDecidesWhatIsDrawn)
{
	const ComputePipelineHandle keepEven = createPipeline("KeepEven");
	ASSERT_FALSE(keepEven.isNull());
	const BufferHandle candidates = numbers({ 0, 1, 2, 3, 5, 6, 7 });
	const BufferHandle kept = numbers(Numbers(8));
	const BufferHandle arguments = draws({ {} });
	const BufferHandle count = numbers({ 0 });

	// Twice: the second frame has other candidates, and starts the counters again.
	const std::array<Numbers, 2> lists{ { { 0, 1, 2, 3, 5, 6, 7 }, { 1, 3, 5, 7, 1, 3, 5 } } };
	const std::array<Reds, 2> expected{ { { 10, 0, 30, 0, 0, 0, 70, 0 }, kNothing } };
	for (std::size_t i = 0; i < lists.size(); ++i) {
		EXPECT_EQ(drawn([&] {
			const DrawIndexedArguments empty{ 6, 0, kFirstIndex, 0, 0 };
			const std::uint32_t zero = 0;
			list->updateBuffer(candidates, 0, lists[i].data(), 28);
			list->updateBuffer(arguments, 0, &empty, sizeof(empty));
			list->updateBuffer(count, 0, &zero, 4);
			list->setComputePipeline(keepEven);
			list->setConstants(0, std::array<std::uint32_t, 4>{ 7 });
			list->setBuffer(0, candidates);
			list->setStorageBuffer(0, kept);
			list->setStorageBuffer(1, arguments);
			list->setStorageBuffer(2, count);
			list->dispatch(1);
			list->barrier(kept, ResourceState::ShaderWrite, ResourceState::ShaderRead);
			list->barrier(arguments, ResourceState::ShaderWrite, ResourceState::IndirectArgument);
			list->barrier(count, ResourceState::ShaderWrite, ResourceState::IndirectArgument);
			list->setInstanceBuffer(kept);
			list->drawIndexedIndirect(arguments, 0, 1, count);
		}), expected[i]) << i;
	}
}

TEST_F(D3D12Instance, AWrongIndirectDrawIsSkipped)
{
	const BufferHandle instances = numbers({ 0 });
	const BufferHandle arguments = draws({ { 6, 1, kFirstIndex, 0, 0 } });
	const BufferHandle count = numbers({ 1 });
	EXPECT_EQ(drawn([&] {
		list->drawIndexedIndirect(arguments, 0, 1);
		expectError("no setInstanceBuffer set it");
		list->setInstanceBuffer(instances);
		list->drawIndexedIndirect({}, 0, 1);
		expectError("Indirect draw of a null or destroyed buffer");
		list->drawIndexedIndirect(vertices, 0, 1);
		expectError("Indirect draw of a buffer that is not a storage buffer");
		list->drawIndexedIndirect(arguments, 0, 2);
		expectError("Indirect draw of 40 bytes at byte 0 of a buffer of 20 bytes");
		list->drawIndexedIndirect(arguments, 0, 0xFFFFFFFFu);
		expectError("of a buffer of 20 bytes");
		list->drawIndexedIndirect(arguments, 2, 1);
		expectError("Indirect draw from byte 2 of a buffer: it must be a multiple of 4");
		list->drawIndexedIndirect(arguments, 0, 1, count, 4);
		expectError("Indirect draw count of 4 bytes at byte 4 of a buffer of 4 bytes");
		list->drawIndexedIndirect(arguments, 0, 0);	// nothing, and no error
	}), kNothing);
	frame([&] {
		list->setRenderTarget(target);
		list->setPipeline(columns);
		list->setInstanceBuffer(instances);
		list->drawIndexedIndirect(arguments, 0, 1);
		expectError("no index buffer is set");
	});
}

// --- Indirect dispatches ---

TEST_F(D3D12Instance, ABufferSaysHowManyGroups)
{
	// Accumulate adds input to result, 64 numbers per group.
	const ComputePipelineHandle accumulate = createPipeline("Accumulate");
	const BufferHandle input = numbers(Numbers(256, 1));
	const BufferHandle result = numbers(Numbers(256, 0));
	const std::array<DispatchArguments, 3> groups{ { { 4, 1, 1 }, { 2, 1, 1 }, { 0, 1, 1 } } };
	const BufferHandle arguments = createBuffer(BufferUsage::Storage, groups.data(), sizeof(groups), sizeof(DispatchArguments));
	ReadbackHandle readback;
	frame([&] {
		list->setComputePipeline(accumulate);
		list->setConstants(0, std::array<std::uint32_t, 4>{ 1, 256 });
		list->setBuffer(0, input);
		list->setStorageBuffer(0, result);
		list->dispatchIndirect(arguments, 12);
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::ShaderWrite);
		list->dispatchIndirect(arguments, 24);	// 0 groups
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(result, 0, 1024);
	});
	Numbers expected(256, 0);
	std::fill_n(expected.begin(), 128, 1u);
	EXPECT_EQ(take(readback), expected);
}

TEST_F(D3D12Instance, AWrongIndirectDispatchIsSkipped)
{
	const ComputePipelineHandle accumulate = createPipeline("Accumulate");
	const BufferHandle input = numbers({ 1 });
	const BufferHandle result = numbers({ 5 });
	const BufferHandle arguments = numbers({ 1, 1, 1 });
	ReadbackHandle readback;
	frame([&] {
		list->dispatchIndirect(arguments);
		expectError("Dispatch skipped: no compute pipeline is set");
		list->setComputePipeline(accumulate);
		list->dispatchIndirect(arguments);
		expectError("Dispatch skipped: the pipeline reads b0");
		list->setConstants(0, std::array<std::uint32_t, 4>{ 1, 1 });
		list->setBuffer(0, input);
		list->setStorageBuffer(0, result);
		list->dispatchIndirect({});
		expectError("Indirect dispatch of a null or destroyed buffer");
		list->dispatchIndirect(arguments, 4);
		expectError("Indirect dispatch of 12 bytes at byte 4 of a buffer of 12 bytes");
		list->dispatchIndirect(arguments, 1);
		expectError("must be a multiple of 4");
		readback = list->readBuffer(result, 0, 4);
	});
	EXPECT_EQ(take(readback), (Numbers{ 5 }));
}

TEST_F(D3D12Instance, ABufferCanBeReadThenWritten)
{
	// Read first, without a barrier: the next one starts from ShaderRead.
	const ComputePipelineHandle accumulate = createPipeline("Accumulate");
	const BufferHandle first = numbers({ 1 });
	const BufferHandle second = numbers({ 10 });
	ReadbackHandle readback;
	frame([&] {
		list->setComputePipeline(accumulate);
		list->setConstants(0, std::array<std::uint32_t, 4>{ 1, 1 });
		list->setBuffer(0, first);
		list->setStorageBuffer(0, second);
		list->dispatch(1);	// second = 11
		list->barrier(first, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		list->barrier(second, ResourceState::ShaderWrite, ResourceState::ShaderRead);
		list->setBuffer(0, second);
		list->setStorageBuffer(0, first);
		list->dispatch(1);	// first = 12
		list->barrier(first, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(first, 0, 4);
	});
	EXPECT_EQ(take(readback), (Numbers{ 12 }));
}
