#include <gtest/gtest.h>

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
#include "RHI/BufferStates.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"
#include "Support/DeviceTest.h"

// ADR-0022, step 2: compute shaders run, and the CPU reads what they wrote. The shader is
// tests/Shaders/Accumulate.cs.hlsl: result = result * factor + input. The validation layer must
// have nothing to say about any of these tests. These tests run on each backend.

namespace {
	using lattice::tests::DeviceTest;
	using lattice::Logger;
	using lattice::rhi::BufferDesc;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::BufferUsage;
	using lattice::rhi::ComputePipelineDesc;
	using lattice::rhi::ComputePipelineHandle;
	using lattice::rhi::Format;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::TextureHandle;

	using Numbers = std::vector<std::uint32_t>;

	// The cbuffer of the shaders.
	struct Settings {
		std::uint32_t factor;
		std::uint32_t count;
		std::uint32_t reserved[2]{};
	};

	class GpuDispatch : public DeviceTest {
	protected:
		void SetUp() override
		{
			DeviceTest::SetUp();
			if (list == nullptr)
				return;
			accumulate = createPipeline("Accumulate");
			ASSERT_FALSE(accumulate.isNull());
		}

		ComputePipelineHandle createPipeline(std::string_view name)
		{
			const ShaderBytecode shader = load(name, ShaderStage::Compute);
			ComputePipelineDesc desc;
			desc.computeShader = &shader;
			desc.name = name;
			return device->createComputePipeline(desc);
		}

		// Draws the last number of the buffer at t1, over the whole target.
		PipelineHandle createDrawPipeline()
		{
			const ShaderBytecode vertex = load("FullScreen", ShaderStage::Vertex);
			const ShaderBytecode pixel = load("BufferColor", ShaderStage::Pixel);
			lattice::rhi::PipelineDesc desc;
			desc.vertexShader = &vertex;
			desc.pixelShader = &pixel;
			desc.renderTargetFormat = Format::RGBA8Unorm;
			desc.name = "Buffer colour";
			return device->createPipeline(desc);
		}

		BufferHandle buffer(const Numbers& values, std::uint32_t stride = 4, BufferUsage usage = BufferUsage::Storage)
		{
			BufferDesc desc;
			desc.usage = usage;
			desc.size = values.size() * 4;
			desc.stride = stride;
			desc.initialData = values.data();
			desc.name = "Test numbers";
			return device->createBuffer(desc);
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

		// Everything Accumulate needs.
		void setAll(BufferHandle input, BufferHandle result, const Settings& settings)
		{
			list->setComputePipeline(accumulate);
			list->setConstants(0, settings);
			list->setBuffer(0, input);
			list->setStorageBuffer(0, result);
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

		ComputePipelineHandle accumulate;
	};
}

// --- What runs ---

TEST_P(GpuDispatch, AShaderComputesWhatTheCpuReads)
{
	const BufferHandle input = buffer({ 1, 2, 3, 4 });
	const BufferHandle result = buffer({ 10, 20, 30, 40 });
	ReadbackHandle readback;
	frame([&] {
		list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		setAll(input, result, { 2, 3 });
		list->dispatch(1);
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(result, 0, 16);
	});
	EXPECT_EQ(take(readback), (Numbers{ 21, 42, 63, 40 }));	// count is 3: the last one does not change
}

TEST_P(GpuDispatch, SeveralGroupsShareTheWork)
{
	Numbers values(1000);
	Numbers expected(1000);
	for (std::uint32_t i = 0; i < 1000; ++i) {
		values[i] = i;
		expected[i] = 5 + i;
	}
	const BufferHandle input = buffer(values);
	const BufferHandle result = buffer(Numbers(1000, 5));
	ReadbackHandle readback;
	frame([&] {
		list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		setAll(input, result, { 1, 1000 });
		list->dispatch(16);	// 16 * 64 = 1024 threads
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(result, 0, 4000);
	});
	EXPECT_EQ(take(readback), expected);
}

TEST_P(GpuDispatch, ADispatchSeesWhatThePreviousOneWrote)
{
	const BufferHandle input = buffer({ 1, 2 });
	const BufferHandle result = buffer({ 0, 0 });
	ReadbackHandle readback;
	frame([&] {
		list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		setAll(input, result, { 1, 2 });
		list->dispatch(1);													// 1, 2
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::ShaderWrite);
		list->setConstants(0, Settings{ 10, 2 });							// a new factor only
		list->dispatch(1);													// 11, 22
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::ShaderWrite);
		list->dispatch(1);													// 111, 222
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(result, 0, 8);
	});
	EXPECT_EQ(take(readback), (Numbers{ 111, 222 }));
}

TEST_P(GpuDispatch, TheResultOfOneIsTheInputOfTheNext)
{
	const BufferHandle first = buffer({ 1, 2 });
	const BufferHandle second = buffer({ 0, 0 });
	const BufferHandle third = buffer({ 100, 100 });
	ReadbackHandle readback;
	frame([&] {
		list->barrier(second, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		list->barrier(third, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		setAll(first, second, { 1, 2 });
		list->dispatch(1);
		list->barrier(second, ResourceState::ShaderWrite, ResourceState::ShaderRead);
		list->setBuffer(0, second);
		list->setStorageBuffer(0, third);
		list->dispatch(1);
		list->barrier(third, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(third, 0, 8);
	});
	EXPECT_EQ(take(readback), (Numbers{ 101, 102 }));
}

TEST_P(GpuDispatch, BothQueuesKnowTheStatesOfComputeAndCopies)
{
	// ComputeRead and CopyDest (ADR-0027, section 1). A state the backend does not translate would be
	// COMMON for D3D12, and the debug layer would complain at the next barrier.
	for (const lattice::rhi::QueueType queue : { lattice::rhi::QueueType::Graphics, lattice::rhi::QueueType::Compute }) {
		SCOPED_TRACE(queue == lattice::rhi::QueueType::Compute ? "compute queue" : "graphics queue");
		const BufferHandle first = buffer({ 1, 2 });
		const BufferHandle second = buffer({ 0, 0 });
		const BufferHandle third = buffer({ 100, 100 });
		// Out of ShaderRead, which the compute queue cannot do.
		list = device->createCommandList();
		ASSERT_NE(list, nullptr);
		frame([&] {
			list->barrier(second, ResourceState::ShaderRead, ResourceState::ShaderWrite);
			list->barrier(third, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		});
		device->waitIdle();
		list = device->createCommandList(queue);
		ASSERT_NE(list, nullptr);
		ReadbackHandle readback;
		frame([&] {
			setAll(first, second, { 1, 2 });
			list->dispatch(1);
			list->barrier(second, ResourceState::ShaderWrite, ResourceState::ComputeRead);
			list->setBuffer(0, second);
			list->setStorageBuffer(0, third);
			list->dispatch(1);
			list->barrier(second, ResourceState::ComputeRead, ResourceState::CopyDest);
			list->barrier(second, ResourceState::CopyDest, ResourceState::CopySource);
			list->barrier(third, ResourceState::ShaderWrite, ResourceState::CopySource);
			readback = list->readBuffer(third, 0, 8);
		});
		EXPECT_EQ(take(readback), (Numbers{ 101, 102 }));
	}
}

TEST_P(GpuDispatch, ADispatchReadsWhatTheCpuJustWrote)
{
	const BufferHandle input = buffer({ 1, 2 });
	const BufferHandle result = buffer({ 0, 0 });
	const Numbers update{ 7, 8 };
	ReadbackHandle readback;
	frame([&] {
		list->barrier(input, ResourceState::ShaderRead, ResourceState::CopyDest);
		list->updateBuffer(input, 0, update.data(), 8);
		list->barrier(input, ResourceState::CopyDest, ResourceState::ShaderRead);
		list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		setAll(input, result, { 1, 2 });
		list->dispatch(1);
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(result, 0, 8);
	});
	EXPECT_EQ(take(readback), update);
}

TEST_P(GpuDispatch, ABufferIsReadyAgainInTheNextFrame)
{
	// Each list starts from the state the one before left the buffer in.
	const BufferHandle input = buffer({ 1, 2 });
	const BufferHandle result = buffer({ 0, 0 });
	for (int i = 0; i < 5; ++i) {
		frame([&] {
			list->barrier(result, i == 0 ? ResourceState::ShaderRead : ResourceState::ShaderWrite, ResourceState::ShaderWrite);
			setAll(input, result, { 1, 2 });
			list->dispatch(1);
		});
	}
	ReadbackHandle readback;
	frame([&] {
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(result, 0, 8);
	});
	EXPECT_EQ(take(readback), (Numbers{ 5, 10 }));
}

TEST_P(GpuDispatch, ABufferKeepsItsStateFromOneListToTheNext)
{
	// The first thing a list does with a buffer can be a barrier from the state the previous list left it
	// in (ADR-0027, section 1). D3D12 has put it back in COMMON meanwhile: the backend must hide it.
	const BufferHandle input = buffer({ 1, 2 });
	const BufferHandle result = buffer({ 0, 0 });
	frame([&] {
		list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		setAll(input, result, { 1, 2 });
		list->dispatch(1);													// 1, 2
	});
	frame([&] {
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::ShaderWrite);
		setAll(input, result, { 1, 2 });
		list->dispatch(1);													// 2, 4
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::ShaderRead);
	});
	const BufferHandle total = buffer({ 100, 100 });
	frame([&] {
		list->barrier(total, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		setAll(result, total, { 1, 2 });
		list->dispatch(1);													// 102, 104
		list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
	});
	ReadbackHandle readback;
	frame([&] {
		list->barrier(total, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(total, 0, 8);
	});
	EXPECT_EQ(take(readback), (Numbers{ 102, 104 }));
}

TEST_P(GpuDispatch, ABarrierAloneInAListIsEnough)
{
	// Nothing uses the buffer in the second list: the third one still finds it in the state it gave.
	const BufferHandle input = buffer({ 1, 2 });
	const BufferHandle result = buffer({ 0, 0 });
	frame([&] {
		list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		setAll(input, result, { 1, 2 });
		list->dispatch(1);
	});
	frame([&] { list->barrier(result, ResourceState::ShaderWrite, ResourceState::ComputeRead); });
	ReadbackHandle readback;
	frame([&] {
		list->barrier(result, ResourceState::ComputeRead, ResourceState::CopySource);
		readback = list->readBuffer(result, 0, 8);
	});
	EXPECT_EQ(take(readback), (Numbers{ 1, 2 }));
}

TEST_P(GpuDispatch, ABarrierBetweenEqualStatesIsAccepted)
{
	// Two copies in a row need one in the RHI (ADR-0027, section 1). D3D12 refuses a transition to the same
	// state: the backend must not record it.
	const BufferHandle numbers = buffer({ 1, 2 });
	ReadbackHandle readback;
	frame([&] {
		list->barrier(numbers, ResourceState::ShaderRead, ResourceState::CopyDest);
		list->barrier(numbers, ResourceState::CopyDest, ResourceState::CopyDest);
		list->barrier(numbers, ResourceState::CopyDest, ResourceState::CopySource);
		readback = list->readBuffer(numbers, 0, 8);
	});
	EXPECT_EQ(take(readback), (Numbers{ 1, 2 }));
}

TEST_P(GpuDispatch, ZeroGroupsDoNothing)
{
	const BufferHandle input = buffer({ 1, 2 });
	const BufferHandle result = buffer({ 3, 4 });
	ReadbackHandle readback;
	frame([&] {
		list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		setAll(input, result, { 1, 2 });
		list->dispatch(0);
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(result, 0, 8);
	});
	EXPECT_EQ(take(readback), (Numbers{ 3, 4 }));
}

// --- Forgotten barriers (ADR-0027, section 1) ---

TEST_P(GpuDispatch, AForgottenFirstBarrierIsAnError)
{
	if (!lattice::rhi::kChecksStates)
		GTEST_SKIP() << "checked in Debug only";
	// D3D12 accepts all of this: only our check can see it, when the list is submitted.
	const BufferHandle input = buffer({ 1, 2 });
	const BufferHandle result = buffer({ 0, 0 });
	frame([&] {
		setAll(input, result, { 1, 2 });
		list->dispatch(1);
	});
	expectError("Wrong or missing barrier on buffer \"Test numbers\"");
	frame([&] { list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource); });
	expectError("first needs it in ShaderWrite, and the lists before left it in ShaderRead");
}

TEST_P(GpuDispatch, ABarrierForgottenBetweenTwoCommandsIsAnError)
{
	if (!lattice::rhi::kChecksStates)
		GTEST_SKIP() << "checked in Debug only";
	const BufferHandle input = buffer({ 1, 2 });
	const BufferHandle result = buffer({ 0, 0 });
	frame([&] {
		list->barrier(input, ResourceState::ShaderRead, ResourceState::CopyDest);
		list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		setAll(input, result, { 1, 2 });
		list->dispatch(1);
		expectError("a command needs it in ShaderRead or ComputeRead, and it is in CopyDest");
		// The table is not built again for this one: it is checked all the same.
		list->barrier(input, ResourceState::CopyDest, ResourceState::ShaderRead);
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::ComputeRead);
		list->dispatch(1);
		expectError("a command needs it in ShaderWrite, and it is in ComputeRead");
	});
	// Each buffer had its error: submitting adds none.
	Logger::getInstance().flush();
	EXPECT_TRUE(errors.empty());
}

// --- Draws and dispatches together ---

TEST_P(GpuDispatch, ADrawReadsWhatADispatchWrote)
{
	const PipelineHandle draw = createDrawPipeline();
	ASSERT_FALSE(draw.isNull());
	lattice::rhi::TextureDesc desc;
	desc.usage = lattice::rhi::TextureUsage::RenderTarget;
	desc.format = Format::RGBA8Unorm;
	desc.width = 4;
	desc.height = 4;
	const TextureHandle target = device->createTexture(desc);
	ASSERT_FALSE(target.isNull());
	const BufferHandle input = buffer({ 1, 50 });
	const BufferHandle result = buffer({ 0, 100 });

	std::array<ReadbackHandle, 2> images;
	ReadbackHandle numbers;
	const auto drawOnce = [&] {
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::ShaderRead);
		list->draw(3);
		list->barrier(target, ResourceState::RenderTarget, ResourceState::CopySource);
		const ReadbackHandle image = list->readTexture(target);
		list->barrier(target, ResourceState::CopySource, ResourceState::RenderTarget);
		list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		return image;
	};
	frame([&] {
		list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		// Everything is set once, both pipelines first. The constants serve both.
		list->setRenderTarget(target);
		list->setViewport({ 0, 0, 4, 4 });
		list->setScissor({ 0, 0, 4, 4 });
		list->setPipeline(draw);
		setAll(input, result, { 1, 2 });
		list->setBuffer(1, result);
		list->dispatch(1);
		images[0] = drawOnce();	// 150
		list->dispatch(1);		// the compute pipeline is still set
		images[1] = drawOnce();	// 200
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
		numbers = list->readBuffer(result, 0, 8);
	});
	EXPECT_EQ(take(numbers), (Numbers{ 2, 200 }));
	const std::array<int, 2> reds{ 150, 200 };
	for (std::size_t i = 0; i < images.size(); ++i) {
		const std::vector<std::byte> pixels = takeBytes(images[i]);
		ASSERT_EQ(pixels.size(), 64u);
		EXPECT_EQ(std::to_integer<int>(pixels[0]), reds[i]);
		EXPECT_EQ(std::to_integer<int>(pixels[60]), reds[i]);
	}
}

TEST_P(GpuDispatch, ADrawWithoutItsBufferIsSkipped)
{
	const PipelineHandle draw = createDrawPipeline();
	lattice::rhi::TextureDesc desc;
	desc.usage = lattice::rhi::TextureUsage::RenderTarget;
	desc.format = Format::RGBA8Unorm;
	desc.width = 4;
	desc.height = 4;
	const TextureHandle target = device->createTexture(desc);
	frame([&] {
		list->setRenderTarget(target);
		list->setPipeline(draw);
		list->setConstants(0, Settings{ 1, 1 });
		list->draw(3);
		expectError("Draw skipped: the pipeline uses t1, and its buffer was not set with setBuffer");
	});
}

// --- What is refused ---

TEST_P(GpuDispatch, ADispatchNeedsEverythingItsShaderUses)
{
	const BufferHandle input = buffer({ 1, 2 });
	const BufferHandle result = buffer({ 3, 4 });
	ReadbackHandle readback;
	frame([&] {
		list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		list->dispatch(1);
		expectError("Dispatch skipped: no compute pipeline is set");
		list->setComputePipeline(accumulate);
		list->dispatch(1);
		expectError("Dispatch skipped: the pipeline reads b0, and no setConstants set it");
		list->setConstants(0, Settings{ 1, 2 });
		list->dispatch(1);
		expectError("Dispatch skipped: the pipeline uses t0, and its buffer was not set with setBuffer");
		list->setBuffer(0, input);
		list->dispatch(1);
		expectError("Dispatch skipped: the pipeline uses u0, and its buffer was not set with setStorageBuffer");
		list->setStorageBuffer(0, result);
		list->dispatch(1, 65536);
		expectError("Dispatch skipped: 1 x 65536 x 1 groups, the most is 65535");
		list->dispatch(1);	// now it runs
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(result, 0, 8);
	});
	EXPECT_EQ(take(readback), (Numbers{ 4, 6 }));
}

TEST_P(GpuDispatch, ANewListForgetsEverything)
{
	const BufferHandle input = buffer({ 1 });
	const BufferHandle result = buffer({ 0 });
	frame([&] { setAll(input, result, { 1, 1 }); });
	frame([&] {
		list->dispatch(1);
		expectError("no compute pipeline is set");
		list->setComputePipeline(accumulate);
		list->setConstants(0, Settings{ 1, 1 });
		list->dispatch(1);
		expectError("t0");
	});
}

TEST_P(GpuDispatch, TheElementsMustHaveTheSizeOfTheShader)
{
	const BufferHandle pairs = buffer({ 1, 2, 3, 4 }, 8);
	const BufferHandle numbers = buffer({ 1, 2, 3, 4 });
	frame([&] {
		setAll(pairs, numbers, { 1, 1 });
		list->dispatch(1);
		expectError("the elements of t0 are 4 bytes in the shader, and 8 in the buffer");
		list->setBuffer(0, numbers);
		list->setStorageBuffer(0, pairs);
		list->dispatch(1);
		expectError("the elements of u0 are 4 bytes in the shader, and 8 in the buffer");
	});
}

TEST_P(GpuDispatch, AWrongBufferIsNotSet)
{
	const BufferHandle vertices = buffer({ 1, 2 }, 4, BufferUsage::Vertex);
	const BufferHandle numbers = buffer({ 1, 2 });
	frame([&] {
		list->setBuffer(24, numbers);
		expectError("slot t24: the last slot is t23");
		list->setBuffer(0, {});
		expectError("slot t0 of a buffer that is null or destroyed");
		list->setBuffer(0, vertices);
		expectError("slot t0 of a buffer that is not a storage buffer");
		list->setStorageBuffer(8, numbers);
		expectError("slot u8: the last slot is u7");
		list->setStorageBuffer(0, {});
		expectError("slot u0 of a buffer that is null or destroyed");
		list->setStorageBuffer(0, vertices);
		expectError("slot u0 of a buffer that is not a storage buffer");
		list->setComputePipeline({});
		expectError("Set of a null or destroyed compute pipeline");
	});
}

TEST_P(GpuDispatch, ATextureTakesThePlaceOfABuffer)
{
	const std::uint32_t pixel = 0xFFFFFFFF;
	const std::array<lattice::rhi::TextureLevel, 1> levels{ { { &pixel } } };
	lattice::rhi::TextureDesc desc;
	desc.usage = lattice::rhi::TextureUsage::Sampled;
	desc.format = Format::RGBA8Unorm;
	desc.width = 1;
	desc.height = 1;
	desc.levels = levels;
	const TextureHandle texture = device->createTexture(desc);
	const BufferHandle input = buffer({ 1 });
	const BufferHandle result = buffer({ 0 });
	ReadbackHandle readback;
	frame([&] {
		list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		setAll(input, result, { 1, 1 });
		list->setTexture(0, texture);
		list->dispatch(1);
		expectError("the pipeline uses t0, and its buffer was not set");
		list->setBuffer(0, input);	// and back
		list->dispatch(1);
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(result, 0, 4);
	});
	EXPECT_EQ(take(readback), (Numbers{ 1 }));
}

TEST_P(GpuDispatch, ADestroyedBufferSkipsTheDispatch)
{
	const BufferHandle input = buffer({ 1 });
	const BufferHandle result = buffer({ 0 });
	frame([&] {
		setAll(input, result, { 1, 1 });
		device->destroy(input);
		device->waitIdle();	// nothing is submitted yet: it is released now
		list->dispatch(1);
		expectError("the pipeline uses t0, and its buffer is destroyed");
	});
}

LATTICE_TEST_ON_EACH_BACKEND(GpuDispatch);
