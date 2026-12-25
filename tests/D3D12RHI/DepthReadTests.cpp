#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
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
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Sampler.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"

// ADR-0022, step 3: the shaders read a depth target, between DepthWrite and ShaderRead barriers. Each
// frame draws a square at a depth of 0.75 over the left half of an 8 x 8 target; with reversed-Z, the
// rest is at 0, the farthest. The debug layer must have nothing to say about any of these tests. They
// need a GPU that runs Direct3D 12; without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::Format;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::TextureDesc;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::TextureUsage;

	constexpr std::uint32_t kSize = 8;

	struct Position {
		float x, y, z;
	};
	const std::array<lattice::rhi::VertexAttribute, 1> kLayout{ { { "POSITION", Format::RGB32Float, 0 } } };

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

	class D3D12DepthRead : public ::testing::Test {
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

			depth = texture(TextureUsage::DepthTarget, Format::D32Float);
			target = texture(TextureUsage::RenderTarget, Format::RGBA8Unorm);
			result = texture(TextureUsage::Storage, Format::R32Float);
			scene = pipeline("Test", "Test", Format::D32Float);
			show = pipeline("FullScreen", "Sampling", Format::Unknown);
			const std::optional<ShaderBytecode> shader = load("CopyDepth", ShaderStage::Compute);
			copy = device->createComputePipeline({ shader ? &*shader : nullptr, "CopyDepth" });
			ASSERT_FALSE(depth.isNull() || target.isNull() || result.isNull() || scene.isNull() || show.isNull() || copy.isNull());

			// The left half at 0.75, then the whole target at 0.25. Clockwise.
			const std::array<Position, 12> vertices{ {
				{ -1, 1, 0.75f }, { 0, 1, 0.75f }, { 0, -1, 0.75f }, { -1, 1, 0.75f }, { 0, -1, 0.75f }, { -1, -1, 0.75f },
				{ -1, 1, 0.25f }, { 1, 1, 0.25f }, { 1, -1, 0.25f }, { -1, 1, 0.25f }, { 1, -1, 0.25f }, { -1, -1, 0.25f },
			} };
			lattice::rhi::BufferDesc desc;
			desc.size = sizeof(vertices);
			desc.stride = sizeof(Position);
			desc.initialData = vertices.data();
			squares = device->createBuffer(desc);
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

		static std::optional<ShaderBytecode> load(std::string_view name, ShaderStage stage)
		{
			return lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, name, stage);
		}

		TextureHandle texture(TextureUsage usage, Format format)
		{
			TextureDesc desc;
			desc.usage = usage;
			desc.format = format;
			desc.width = kSize;
			desc.height = kSize;
			return device->createTexture(desc);
		}

		PipelineHandle pipeline(std::string_view vertexName, std::string_view pixelName, Format depthFormat)
		{
			const std::optional<ShaderBytecode> vertex = load(vertexName, ShaderStage::Vertex);
			const std::optional<ShaderBytecode> pixel = load(pixelName, ShaderStage::Pixel);
			if (!vertex || !pixel)
				return {};
			lattice::rhi::PipelineDesc desc;
			desc.vertexShader = &*vertex;
			desc.pixelShader = &*pixel;
			if (depthFormat != Format::Unknown) {
				desc.vertexAttributes = kLayout;
				desc.vertexStride = sizeof(Position);
			}
			desc.renderTargetFormat = Format::RGBA8Unorm;
			desc.depthFormat = depthFormat;
			return device->createPipeline(desc);
		}

		// Draws one of the two squares, depth in the DepthWrite state.
		void drawSquare(std::uint32_t firstVertex)
		{
			list->setRenderTarget(target, depth);
			list->setViewport({ 0, 0, kSize, kSize });
			list->setScissor({ 0, 0, kSize, kSize });
			list->setPipeline(scene);
			list->setVertexBuffer(squares);
			list->draw(6, firstVertex);
		}

		// Copies the depth, in the ShaderRead state, with the compute shader, and reads the copy. result
		// is in the ShaderRead state before and after.
		ReadbackHandle readDepth()
		{
			list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
			list->setComputePipeline(copy);
			list->setTexture(0, depth);
			list->setStorageTexture(0, result);
			list->dispatch(1);
			list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
			const ReadbackHandle readback = list->readTexture(result);
			list->barrier(result, ResourceState::CopySource, ResourceState::ShaderRead);
			return readback;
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

		template<typename T>
		std::vector<T> take(ReadbackHandle readback)
		{
			device->waitIdle();
			const std::optional<ReadbackData> data = device->takeReadback(readback);
			if (!data) {
				ADD_FAILURE() << "no data";
				return {};
			}
			std::vector<T> values(data->pixels.size() / sizeof(T));
			std::memcpy(values.data(), data->pixels.data(), values.size() * sizeof(T));
			return values;
		}

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
		TextureHandle depth, target, result;
		PipelineHandle scene, show;
		lattice::rhi::ComputePipelineHandle copy;
		BufferHandle squares;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel = Level::Info;
	};
}

TEST_F(D3D12DepthRead, AComputeShaderReadsTheDepthDrawn)
{
	ReadbackHandle readback;
	frame([&] {
		list->clearDepth(depth);
		drawSquare(0);
		list->barrier(depth, ResourceState::DepthWrite, ResourceState::ShaderRead);
		readback = readDepth();
	});
	const std::vector<float> depths = take<float>(readback);
	ASSERT_EQ(depths.size(), kSize * kSize);
	for (std::uint32_t y = 0; y < kSize; ++y)
		for (std::uint32_t x = 0; x < kSize; ++x)
			ASSERT_FLOAT_EQ(depths[y * kSize + x], x < kSize / 2 ? 0.75f : 0.0f) << x << ", " << y;
}

TEST_F(D3D12DepthRead, APixelShaderReadsItInTheRedChannel)
{
	const lattice::rhi::SamplerHandle sampler = device->createSampler({ lattice::rhi::Filter::Nearest, lattice::rhi::Filter::Nearest });
	ReadbackHandle readback;
	frame([&] {
		list->clearDepth(depth);
		drawSquare(0);
		list->barrier(depth, ResourceState::DepthWrite, ResourceState::ShaderRead);
		list->setRenderTarget(target);	// without a depth target: it is being read
		list->setPipeline(show);
		list->setTexture(0, depth);
		list->setSampler(0, sampler);
		list->draw(3);
		list->barrier(target, ResourceState::RenderTarget, ResourceState::CopySource);
		readback = list->readTexture(target);
	});
	using Color = std::array<std::uint8_t, 4>;
	const std::vector<Color> pixels = take<Color>(readback);
	ASSERT_EQ(pixels.size(), kSize * kSize);
	EXPECT_EQ(pixels.front(), (Color{ 191, 0, 0, 255 }));	// 0.75 * 255
	EXPECT_EQ(pixels.back(), (Color{ 0, 0, 0, 255 }));
}

TEST_F(D3D12DepthRead, ADrawGoesOnWithTheSameDepthOnceRead)
{
	std::array<ReadbackHandle, 2> readbacks;
	frame([&] {
		list->clearDepth(depth);
		drawSquare(0);
		list->barrier(depth, ResourceState::DepthWrite, ResourceState::ShaderRead);
		readbacks[0] = readDepth();
		list->barrier(depth, ResourceState::ShaderRead, ResourceState::DepthWrite);
		drawSquare(6);	// 0.25: hidden behind the first one on the left
		list->barrier(depth, ResourceState::DepthWrite, ResourceState::ShaderRead);
		readbacks[1] = readDepth();
	});
	EXPECT_FLOAT_EQ(take<float>(readbacks[0]).back(), 0.0f);
	const std::vector<float> depths = take<float>(readbacks[1]);
	EXPECT_FLOAT_EQ(depths.front(), 0.75f);
	EXPECT_FLOAT_EQ(depths.back(), 0.25f);
}

TEST_F(D3D12DepthRead, ItKeepsItsStateFromOneFrameToTheNext)
{
	frame([&] {
		list->clearDepth(depth);
		drawSquare(0);
		list->barrier(depth, ResourceState::DepthWrite, ResourceState::ShaderRead);
	});
	ReadbackHandle readback;
	frame([&] { readback = readDepth(); });
	EXPECT_FLOAT_EQ(take<float>(readback).front(), 0.75f);
}
