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

#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"
#include "Support/DeviceTest.h"

// ADR-0022, step 5: the compute queue, how to know where the GPU is in the work of each queue, and how one
// waits for the other. The validation layer must have nothing to say about any of these tests. They run on
// each backend; those that stop a queue look inside Direct3D 12, in tests/D3D12RHI.

namespace {
	using lattice::Logger;
	using lattice::tests::DeviceTest;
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

	using Numbers = std::vector<std::uint32_t>;

	class GpuQueue : public DeviceTest {
	protected:
		void SetUp() override
		{
			DeviceTest::SetUp();
			if (list == nullptr)
				return;
			computes = device->createCommandList(QueueType::Compute);
			ASSERT_NE(computes, nullptr);
		}
		void TearDown() override
		{
			if (device != nullptr)
				device->waitIdle();
			computes.reset();
			DeviceTest::TearDown();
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
			list->begin();
			list->barrier(buffer, ResourceState::ShaderRead, state);
			list->end();
			device->submit(*list);
			device->endFrame();
			device->waitIdle();
		}

		// Records result = result * factor + input in commands.
		void accumulate(CommandList& commands, BufferHandle input, BufferHandle result, std::uint32_t factor, std::uint32_t count = 1)
		{
			if (_accumulate.isNull())
				_accumulate = createPipeline("Accumulate");
			commands.setComputePipeline(_accumulate);
			commands.setConstants(0, std::array<std::uint32_t, 4>{ factor, count });
			commands.setBuffer(0, input);
			commands.setStorageBuffer(0, result);
			commands.dispatch((count + 63) / 64);
		}

		std::unique_ptr<CommandList> computes;	// for the compute queue
	private:
		ComputePipelineHandle _accumulate;
	};
}

TEST_P(GpuQueue, SubmitSaysWhereTheListEnds)
{
	// Each queue counts its own lists.
	for (std::uint64_t frame = 1; frame <= 4; ++frame) {
		device->beginFrame();
		list->begin();
		list->end();
		computes->begin();
		computes->end();
		const SyncPoint drawn = device->submit(*list);
		const SyncPoint computed = device->submit(*computes);
		device->endFrame();
		EXPECT_EQ(drawn.queue, QueueType::Graphics);
		EXPECT_EQ(drawn.value, frame);
		EXPECT_EQ(computed.queue, QueueType::Compute);
		EXPECT_EQ(computed.value, frame);
	}
}

TEST_P(GpuQueue, ADefaultPointIsNothingToWaitFor)
{
	EXPECT_EQ(SyncPoint{}.value, 0u);
}

// --- The compute queue ---

TEST_P(GpuQueue, AComputeListComputes)
{
	// The input is filled by the graphics queue: the compute one waits for that by itself.
	const BufferHandle result = buffer(Numbers(1000, 10));
	prepare(result, ResourceState::ShaderWrite);
	const BufferHandle input = buffer(Numbers(1000, 7));
	device->beginFrame();
	computes->begin();
	accumulate(*computes, input, result, 2, 1000);
	computes->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
	const ReadbackHandle readback = computes->readBuffer(result, 0, 4000);
	computes->end();
	device->submit(*computes);
	device->endFrame();
	EXPECT_EQ(take(readback), Numbers(1000, 27));
}

TEST_P(GpuQueue, AComputeListCopiesAndReadsArguments)
{
	const BufferHandle input = buffer(Numbers(128, 0));
	const BufferHandle result = buffer(Numbers(128, 0));
	const BufferHandle arguments = buffer({ 0, 0, 0 });
	prepare(input, ResourceState::CopyDest);
	prepare(arguments, ResourceState::CopyDest);
	prepare(result, ResourceState::ShaderWrite);
	device->beginFrame();
	computes->begin();
	const Numbers ones(128, 1);
	const DispatchArguments groups{ 1 };
	computes->updateBuffer(input, 0, ones.data(), 512);
	computes->updateBuffer(arguments, 0, &groups, sizeof(groups));
	computes->barrier(input, ResourceState::CopyDest, ResourceState::ComputeRead);
	computes->barrier(arguments, ResourceState::CopyDest, ResourceState::IndirectArgument);
	accumulate(*computes, input, result, 1, 128);	// all
	computes->barrier(result, ResourceState::ShaderWrite, ResourceState::ShaderWrite);
	computes->dispatchIndirect(arguments);			// the first 64
	// Read, then written again.
	computes->barrier(result, ResourceState::ShaderWrite, ResourceState::ComputeRead);
	computes->barrier(input, ResourceState::ComputeRead, ResourceState::ShaderWrite);
	accumulate(*computes, result, input, 1, 128);
	computes->barrier(input, ResourceState::ShaderWrite, ResourceState::CopySource);
	const ReadbackHandle readback = computes->readBuffer(input, 0, 512);
	computes->end();
	device->submit(*computes);
	device->endFrame();

	Numbers expected(128, 2);
	std::fill_n(expected.begin(), 64, 3u);
	EXPECT_EQ(take(readback), expected);
}

TEST_P(GpuQueue, AComputeListCannotDraw)
{
	const BufferHandle numbers = buffer({ 1 });
	TextureDesc desc;
	desc.usage = TextureUsage::RenderTarget;
	desc.format = Format::RGBA8Unorm;
	desc.width = desc.height = 4;
	const TextureHandle target = device->createTexture(desc);
	const std::array<std::byte, 4> pixel{};
	const std::array<lattice::rhi::TextureLevel, 1> levels{ { { pixel.data(), 4 } } };
	desc.usage = TextureUsage::Sampled;
	desc.width = desc.height = 1;
	desc.levels = levels;
	const TextureHandle sampled = device->createTexture(desc);
	ASSERT_FALSE(sampled.isNull());

	device->beginFrame();
	computes->begin();
	const auto refused = [&](std::string_view call) { expectError(std::string(call) + " ignored: a command list of the compute queue cannot draw"); };
	computes->clearRenderTarget(target, { 0, 0, 0, 1 });
	refused("clearRenderTarget");
	computes->clearDepth({});
	refused("clearDepth");
	computes->setRenderTarget(target);
	refused("setRenderTarget");
	computes->setViewport({ 0, 0, 4, 4 });
	refused("setViewport");
	computes->setScissor({ 0, 0, 4, 4 });
	refused("setScissor");
	computes->setPipeline({});
	refused("setPipeline");
	computes->setVertexBuffer(numbers);
	refused("setVertexBuffer");
	computes->setIndexBuffer(numbers);
	refused("setIndexBuffer");
	computes->setInstanceBuffer(numbers);
	refused("setInstanceBuffer");
	computes->draw(3);
	refused("draw");
	computes->drawIndexed(3);
	refused("drawIndexed");
	computes->drawIndexedIndirect(numbers, 0, 1);
	refused("drawIndexedIndirect");
	// Before, then after.
	for (const auto& [state, name] : { std::pair{ ResourceState::RenderTarget, "RenderTarget" }, std::pair{ ResourceState::DepthWrite, "DepthWrite" },
			std::pair{ ResourceState::Present, "Present" }, std::pair{ ResourceState::ShaderRead, "ShaderRead" } }) {
		const std::string text = std::string("cannot use the ") + name + " state, only CopySource or CopyDest or ComputeRead or ShaderWrite or IndirectArgument";
		computes->barrier(target, state, ResourceState::ComputeRead);
		expectError(text);
		computes->barrier(numbers, ResourceState::ComputeRead, state);
		expectError(text);
	}
	EXPECT_TRUE(computes->readTexture(sampled).isNull());
	expectError("Read of a sampled texture in a command list of the compute queue");
	computes->end();
	device->submit(*computes);
	device->endFrame();
}

// --- One waits for the other ---

TEST_P(GpuQueue, AResultGoesFromOneToTheOtherManyTimes)
{
	// Each step needs the one before: value = value * 3 + 1, on one queue then the other, with enough
	// numbers for a missing wait to show.
	constexpr std::uint32_t kCount = 65536;
	const BufferHandle one = buffer(Numbers(kCount, 1));
	const BufferHandle value = buffer(Numbers(kCount, 0));
	prepare(value, ResourceState::ShaderWrite);	// and it stays there: both queues know this state
	SyncPoint drawn;
	std::uint32_t expected = 0;
	for (int i = 0; i < 100; ++i) {
		device->beginFrame();
		computes->begin();
		accumulate(*computes, one, value, 3, kCount);
		computes->end();
		list->begin();
		accumulate(*list, one, value, 3, kCount);
		list->end();
		const SyncPoint computed = device->submit(*computes, { drawn });	// of the previous frame
		drawn = device->submit(*list, { computed });
		device->endFrame();
		expected = (expected * 3 + 1) * 3 + 1;
	}
	device->beginFrame();
	list->begin();
	list->barrier(value, ResourceState::ShaderWrite, ResourceState::CopySource);
	const ReadbackHandle readback = list->readBuffer(value, 0, kCount * 4);
	list->end();
	device->submit(*list);
	device->endFrame();
	EXPECT_EQ(take(readback), Numbers(kCount, expected));
}

TEST_P(GpuQueue, ATextureGoesFromOneToTheOther)
{
	// The graphics queue makes the barriers from and to ShaderRead (ADR-0027, section 2).
	const ComputePipelineHandle paint = createPipeline("Paint");
	TextureDesc desc;
	desc.usage = TextureUsage::Storage;
	desc.format = Format::RGBA8Unorm;
	desc.width = desc.height = 8;
	const TextureHandle image = device->createTexture(desc);
	const std::unique_ptr<CommandList> last = device->createCommandList();

	device->beginFrame();
	list->begin();
	list->barrier(image, ResourceState::ShaderRead, ResourceState::ShaderWrite);
	list->end();
	computes->begin();
	computes->setComputePipeline(paint);
	computes->setConstants(0, std::array<float, 4>{ 1.0f });
	computes->setStorageTexture(1, image);
	computes->dispatch(1);
	computes->barrier(image, ResourceState::ShaderWrite, ResourceState::ComputeRead);
	computes->end();
	last->begin();
	last->barrier(image, ResourceState::ComputeRead, ResourceState::CopySource);
	const ReadbackHandle readback = last->readTexture(image);
	last->barrier(image, ResourceState::CopySource, ResourceState::ShaderRead);
	last->end();
	const SyncPoint computed = device->submit(*computes, { device->submit(*list) });
	device->submit(*last, { computed });
	device->endFrame();

	const Numbers pixels = take(readback);
	ASSERT_EQ(pixels.size(), 64u);
	EXPECT_EQ(pixels[0], 0xFFFF0000u);
	EXPECT_EQ(pixels[63], 0xFFFF0707u);	// the last column and row
}

LATTICE_TEST_ON_EACH_BACKEND(GpuQueue);
