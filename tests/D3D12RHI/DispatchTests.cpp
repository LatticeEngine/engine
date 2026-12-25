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

#include <d3d12sdklayers.h>

#include "D3D12/DescriptorHeaps.h"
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

// ADR-0022, step 2: compute shaders run, and the CPU reads what they wrote. The shader is
// tests/Shaders/Accumulate.cs.hlsl: result = result * factor + input. The debug layer must have
// nothing to say about any of these tests. They need a GPU that runs Direct3D 12; without one (CI),
// they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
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

	class D3D12Dispatch : public ::testing::Test {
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
			accumulate = createPipeline("Accumulate");
			ASSERT_FALSE(accumulate.isNull());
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

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
		ComputePipelineHandle accumulate;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel = Level::Info;
	};
}

// --- What runs ---

TEST_F(D3D12Dispatch, AShaderComputesWhatTheCpuReads)
{
	const BufferHandle input = buffer({ 1, 2, 3, 4 });
	const BufferHandle result = buffer({ 10, 20, 30, 40 });
	ReadbackHandle readback;
	frame([&] {
		setAll(input, result, { 2, 3 });
		list->dispatch(1);
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(result, 0, 16);
	});
	EXPECT_EQ(take(readback), (Numbers{ 21, 42, 63, 40 }));	// count is 3: the last one does not change
}

TEST_F(D3D12Dispatch, SeveralGroupsShareTheWork)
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
		setAll(input, result, { 1, 1000 });
		list->dispatch(16);	// 16 * 64 = 1024 threads
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(result, 0, 4000);
	});
	EXPECT_EQ(take(readback), expected);
}

TEST_F(D3D12Dispatch, ADispatchSeesWhatThePreviousOneWrote)
{
	const BufferHandle input = buffer({ 1, 2 });
	const BufferHandle result = buffer({ 0, 0 });
	ReadbackHandle readback;
	frame([&] {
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

TEST_F(D3D12Dispatch, TheResultOfOneIsTheInputOfTheNext)
{
	const BufferHandle first = buffer({ 1, 2 });
	const BufferHandle second = buffer({ 0, 0 });
	const BufferHandle third = buffer({ 100, 100 });
	ReadbackHandle readback;
	frame([&] {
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

TEST_F(D3D12Dispatch, ADispatchReadsWhatTheCpuJustWrote)
{
	const BufferHandle input = buffer({ 1, 2 });
	const BufferHandle result = buffer({ 0, 0 });
	const Numbers update{ 7, 8 };
	ReadbackHandle readback;
	frame([&] {
		list->updateBuffer(input, 0, update.data(), 8);
		setAll(input, result, { 1, 2 });
		list->dispatch(1);
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(result, 0, 8);
	});
	EXPECT_EQ(take(readback), update);
}

TEST_F(D3D12Dispatch, ABufferIsReadyAgainInTheNextFrame)
{
	// No barrier between two lists: the buffer is back in Common at the start of each one.
	const BufferHandle input = buffer({ 1, 2 });
	const BufferHandle result = buffer({ 0, 0 });
	for (int i = 0; i < 5; ++i) {
		frame([&] {
			setAll(input, result, { 1, 2 });
			list->dispatch(1);
		});
	}
	ReadbackHandle readback;
	frame([&] { readback = list->readBuffer(result, 0, 8); });
	EXPECT_EQ(take(readback), (Numbers{ 5, 10 }));
}

TEST_F(D3D12Dispatch, ZeroGroupsDoNothing)
{
	const BufferHandle input = buffer({ 1, 2 });
	const BufferHandle result = buffer({ 3, 4 });
	ReadbackHandle readback;
	frame([&] {
		setAll(input, result, { 1, 2 });
		list->dispatch(0);
		list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
		readback = list->readBuffer(result, 0, 8);
	});
	EXPECT_EQ(take(readback), (Numbers{ 3, 4 }));
}

// --- Draws and dispatches together ---

TEST_F(D3D12Dispatch, ADrawReadsWhatADispatchWrote)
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

TEST_F(D3D12Dispatch, ADrawWithoutItsBufferIsSkipped)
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

TEST_F(D3D12Dispatch, ADispatchNeedsEverythingItsShaderUses)
{
	const BufferHandle input = buffer({ 1, 2 });
	const BufferHandle result = buffer({ 3, 4 });
	ReadbackHandle readback;
	frame([&] {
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

TEST_F(D3D12Dispatch, ANewListForgetsEverything)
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

TEST_F(D3D12Dispatch, TheElementsMustHaveTheSizeOfTheShader)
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

TEST_F(D3D12Dispatch, AWrongBufferIsNotSet)
{
	const BufferHandle vertices = buffer({ 1, 2 }, 4, BufferUsage::Vertex);
	const BufferHandle numbers = buffer({ 1, 2 });
	frame([&] {
		list->setBuffer(16, numbers);
		expectError("slot t16: the last slot is t15");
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

TEST_F(D3D12Dispatch, ATextureTakesThePlaceOfABuffer)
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

TEST_F(D3D12Dispatch, ADestroyedBufferSkipsTheDispatch)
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

TEST_F(D3D12Dispatch, ADestroyedBufferGivesItsViewsBack)
{
	// Two views each: without them back, the heap would be full halfway.
	for (std::uint32_t i = 0; i < 4; ++i) {
		std::vector<BufferHandle> buffers;
		for (std::uint32_t j = 0; j < lattice::d3d12::DescriptorHeaps::kMaxViews / 6; ++j) {
			BufferDesc desc;
			desc.usage = BufferUsage::Storage;
			desc.size = 16;
			desc.stride = 16;
			buffers.push_back(device->createBuffer(desc));
			ASSERT_FALSE(buffers.back().isNull()) << i << ", " << j;
		}
		for (const BufferHandle handle : buffers)
			device->destroy(handle);
		device->waitIdle();
	}
}
