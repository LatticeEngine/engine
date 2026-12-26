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

#include "D3D12/DescriptorHeaps.h"
#include "D3D12/Device.h"
#include "D3D12/Texture.h"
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

// ADR-0022, step 3: textures compute shaders write (TextureUsage::Storage), in the ShaderRead state
// until a barrier. The debug layer must have nothing to say about any of these tests. They need a GPU
// that runs Direct3D 12; without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::d3d12::DescriptorHeaps;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ComputePipelineHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::TextureDesc;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::TextureUsage;

	constexpr std::array<Format, 4> kFormats{ Format::RGBA8Unorm, Format::RGBA16Float, Format::R32Float, Format::R32Uint };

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

	class D3D12StorageTexture : public ::testing::Test {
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

		static TextureDesc describe(Format format, std::uint32_t width, std::uint32_t height, std::uint32_t levelCount = 1)
		{
			TextureDesc desc;
			desc.usage = TextureUsage::Storage;
			desc.format = format;
			desc.width = width;
			desc.height = height;
			desc.levelCount = levelCount;
			desc.name = "Storage test";
			return desc;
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

		// The one error logged since the last call has this text.
		void expectError(std::string_view text)
		{
			Logger::getInstance().flush();
			EXPECT_EQ(errors.size(), 1u);
			const std::string error = errors.empty() ? std::string() : errors.front();
			errors.clear();
			EXPECT_NE(error.find(text), std::string::npos) << error;
		}

		ComputePipelineHandle pipeline(std::string_view name)
		{
			const std::optional<ShaderBytecode> shader = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, name, ShaderStage::Compute);
			lattice::rhi::ComputePipelineDesc desc;
			desc.computeShader = shader ? &*shader : nullptr;
			desc.name = name;
			const ComputePipelineHandle handle = device->createComputePipeline(desc);
			EXPECT_FALSE(handle.isNull());
			return handle;
		}

		// Reads a texture in the ShaderWrite state, and leaves it in it.
		ReadbackHandle readWritten(TextureHandle texture, std::uint32_t level = 0)
		{
			list->barrier(texture, ResourceState::ShaderWrite, ResourceState::CopySource);
			const ReadbackHandle readback = list->readTexture(texture, level);
			list->barrier(texture, ResourceState::CopySource, ResourceState::ShaderWrite);
			return readback;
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
			std::vector<T> result(data->pixels.size() / sizeof(T));
			std::memcpy(result.data(), data->pixels.data(), result.size() * sizeof(T));
			return result;
		}

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel = Level::Info;
	};
}

TEST_F(D3D12StorageTexture, EveryFormatHasItsViews)
{
	for (const Format format : kFormats) {
		SCOPED_TRACE(static_cast<int>(format));
		const TextureHandle handle = device->createTexture(describe(format, 64, 32));
		const lattice::d3d12::Texture* texture = device->texture(handle);
		ASSERT_NE(texture, nullptr);
		EXPECT_EQ(texture->format, format);
		EXPECT_NE(texture->srv.ptr, 0u);
		EXPECT_EQ(texture->uavs.size(), 1u);
		EXPECT_EQ(texture->rtv.ptr, 0u);
		EXPECT_EQ(texture->dsv.ptr, 0u);
	}
}

TEST_F(D3D12StorageTexture, EachLevelHasItsOwnView)
{
	const lattice::d3d12::Texture* texture = device->texture(device->createTexture(describe(Format::R32Float, 64, 32, 7)));
	ASSERT_NE(texture, nullptr);
	EXPECT_EQ(texture->resource->GetDesc().MipLevels, 7u);	// 64, 32, 16, 8, 4, 2, 1
	ASSERT_EQ(texture->uavs.size(), 7u);
	for (std::size_t i = 1; i < texture->uavs.size(); ++i)
		EXPECT_NE(texture->uavs[i].ptr, texture->uavs[i - 1].ptr);
}

TEST_F(D3D12StorageTexture, EachLevelCanBeReadBack)
{
	// Their pixels have no defined value: only the sizes are checked, and the debug layer the states.
	for (const Format format : kFormats) {
		SCOPED_TRACE(static_cast<int>(format));
		const TextureHandle texture = device->createTexture(describe(format, 20, 10, 2));
		std::array<ReadbackHandle, 2> readbacks;
		frame([&] {
			list->barrier(texture, ResourceState::ShaderRead, ResourceState::ShaderWrite);
			list->barrier(texture, ResourceState::ShaderWrite, ResourceState::CopySource);
			readbacks[0] = list->readTexture(texture);
			readbacks[1] = list->readTexture(texture, 1);
			list->barrier(texture, ResourceState::CopySource, ResourceState::ShaderRead);
		});
		device->waitIdle();
		for (std::uint32_t level = 0; level < 2; ++level) {
			const std::optional<ReadbackData> data = device->takeReadback(readbacks[level]);
			ASSERT_TRUE(data.has_value());
			EXPECT_EQ(data->format, format);
			EXPECT_EQ(data->width, 20u >> level);
			EXPECT_EQ(data->height, 10u >> level);
			EXPECT_EQ(data->pixels.size(), static_cast<std::size_t>(data->width) * data->height * lattice::rhi::bytesPerPixel(format));
		}
	}
}

TEST_F(D3D12StorageTexture, OtherFormatsAreRefused)
{
	for (const Format format : { Format::Unknown, Format::RGBA8UnormSrgb, Format::D32Float, Format::RGB32Float }) {
		EXPECT_TRUE(device->createTexture(describe(format, 4, 4)).isNull());
		expectError("the format of a storage texture must be RGBA8Unorm, RGBA16Float, R32Float or R32Uint");
	}
}

TEST_F(D3D12StorageTexture, AWrongNumberOfLevelsIsRefused)
{
	EXPECT_TRUE(device->createTexture(describe(Format::R32Uint, 64, 32, 0)).isNull());
	expectError("its levelCount is 0, 64x32 pixels take from 1 to 7");
	EXPECT_TRUE(device->createTexture(describe(Format::R32Uint, 64, 32, 8)).isNull());
	expectError("its levelCount is 8, 64x32 pixels take from 1 to 7");

	const std::uint32_t pixel = 0;
	const std::array<lattice::rhi::TextureLevel, 1> levels{ { { &pixel } } };
	TextureDesc desc = describe(Format::R32Uint, 1, 1);
	desc.levels = levels;
	EXPECT_TRUE(device->createTexture(desc).isNull());
	expectError("takes no levels but a levelCount");
}

TEST_F(D3D12StorageTexture, ItsViewsComeBack)
{
	// 5 views each (4 levels): the heap is full after 1638 of them, and the last one fails halfway.
	const TextureDesc desc = describe(Format::R32Uint, 8, 8, 4);
	for (int round = 0; round < 2; ++round) {
		std::vector<TextureHandle> textures;
		for (std::uint32_t i = 0; i < DescriptorHeaps::kMaxViews / 5; ++i) {
			textures.push_back(device->createTexture(desc));
			ASSERT_FALSE(textures.back().isNull()) << round << ", " << i;
		}
		EXPECT_TRUE(device->createTexture(desc).isNull());
		expectError("views of textures and buffers are all in use");
		// What the failure took is free again: there is room for one smaller texture.
		textures.push_back(device->createTexture(describe(Format::R32Uint, 8, 8)));
		EXPECT_FALSE(textures.back().isNull());
		for (const TextureHandle texture : textures)
			device->destroy(texture);
		device->waitIdle();
	}
}

// --- Written by a shader ---

namespace {
	// A pixel of Paint.cs.hlsl, in a format of 4 x 8 bits.
	using Color = std::array<std::uint8_t, 4>;
}

TEST_F(D3D12StorageTexture, AShaderPaintsAnImage)
{
	const TextureHandle image = device->createTexture(describe(Format::RGBA8Unorm, 20, 10));
	const ComputePipelineHandle paint = pipeline("Paint");
	ReadbackHandle readback;
	frame([&] {
		list->barrier(image, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		list->setComputePipeline(paint);
		list->setConstants(0, std::array<float, 4>{ 1.0f });
		list->setStorageTexture(1, image);
		list->dispatch(3, 2);	// 24 x 16 pixels: some are outside
		readback = readWritten(image);
	});
	const std::vector<Color> pixels = take<Color>(readback);
	ASSERT_EQ(pixels.size(), 200u);
	for (std::uint8_t y = 0; y < 10; ++y)
		for (std::uint8_t x = 0; x < 20; ++x)
			ASSERT_EQ(pixels[y * 20u + x], (Color{ x, y, 255, 255 })) << int(x) << ", " << int(y);
}

TEST_F(D3D12StorageTexture, AColourCanBeAboveOne)
{
	const TextureHandle image = device->createTexture(describe(Format::RGBA16Float, 8, 8));
	const ComputePipelineHandle paint = pipeline("Paint");
	ReadbackHandle readback;
	frame([&] {
		list->barrier(image, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		list->setComputePipeline(paint);
		list->setConstants(0, std::array<float, 4>{ 16.0f });
		list->setStorageTexture(1, image);
		list->dispatch(1);
		readback = readWritten(image);
	});
	const std::vector<std::array<std::uint16_t, 4>> pixels = take<std::array<std::uint16_t, 4>>(readback);
	ASSERT_EQ(pixels.size(), 64u);
	EXPECT_EQ(pixels[0], (std::array<std::uint16_t, 4>{ 0, 0, 0x4C00, 0x3C00 }));	// 0, 0, 16, 1 in 16 bits
}

TEST_F(D3D12StorageTexture, EachLevelIsWrittenAlone)
{
	const TextureHandle image = device->createTexture(describe(Format::RGBA8Unorm, 8, 8, 3));
	const ComputePipelineHandle paint = pipeline("Paint");
	std::array<ReadbackHandle, 3> readbacks;
	frame([&] {
		list->barrier(image, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		list->setComputePipeline(paint);
		for (std::uint32_t level = 0; level < 3; ++level) {
			list->setConstants(0, std::array<float, 4>{ level * 0.2f });
			list->setStorageTexture(1, image, level);
			list->dispatch(1);
		}
		for (std::uint32_t level = 0; level < 3; ++level)
			readbacks[level] = readWritten(image, level);
	});
	for (std::uint32_t level = 0; level < 3; ++level) {
		const std::vector<Color> pixels = take<Color>(readbacks[level]);
		const std::uint32_t side = 8u >> level;
		ASSERT_EQ(pixels.size(), side * side);
		const std::uint8_t last = static_cast<std::uint8_t>(side - 1);
		EXPECT_EQ(pixels.back(), (Color{ last, last, static_cast<std::uint8_t>(level * 51), 255 })) << level;
	}
}

TEST_F(D3D12StorageTexture, AShaderReadsTheFloatsItWrites)
{
	const TextureHandle image = device->createTexture(describe(Format::R32Float, 8, 1));
	const ComputePipelineHandle ramp = pipeline("Ramp");
	ReadbackHandle readback;
	frame([&] {
		list->barrier(image, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		list->setComputePipeline(ramp);
		list->setStorageTexture(0, image);
		list->setConstants(0, std::array<float, 4>{ 0.0f });
		list->dispatch(1);		// column + 0.5
		list->barrier(image, ResourceState::ShaderWrite, ResourceState::ShaderWrite);
		list->setConstants(0, std::array<float, 4>{ 100.0f });
		list->dispatch(1);		// 101 times that
		readback = readWritten(image);
	});
	const std::vector<float> pixels = take<float>(readback);
	ASSERT_EQ(pixels.size(), 8u);
	for (std::size_t x = 0; x < pixels.size(); ++x)
		EXPECT_FLOAT_EQ(pixels[x], 101.0f * (static_cast<float>(x) + 0.5f));
}

TEST_F(D3D12StorageTexture, ManyThreadsCountInOnePixel)
{
	const TextureHandle source = device->createTexture(describe(Format::R32Uint, 50, 30));
	const TextureHandle total = device->createTexture(describe(Format::R32Uint, 1, 1));
	const ComputePipelineHandle fill = pipeline("Fill");
	const ComputePipelineHandle add = pipeline("Total");
	ReadbackHandle readback;
	frame([&] {
		list->barrier(source, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		list->barrier(total, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		list->setComputePipeline(fill);
		list->setConstants(0, std::array<std::uint32_t, 4>{ 3 });
		list->setStorageTexture(0, source);
		list->dispatch(7, 4);
		list->setConstants(0, std::array<std::uint32_t, 4>{ 1000 });
		list->setStorageTexture(0, total);
		list->dispatch(1);
		list->barrier(source, ResourceState::ShaderWrite, ResourceState::ShaderRead);
		list->barrier(total, ResourceState::ShaderWrite, ResourceState::ShaderWrite);
		list->setComputePipeline(add);
		list->setTexture(0, source);
		list->dispatch(7, 4);
		readback = readWritten(total);
	});
	EXPECT_EQ(take<std::uint32_t>(readback), (std::vector<std::uint32_t>{ 1000 + 3 * 50 * 30 }));
}

TEST_F(D3D12StorageTexture, ADrawShowsWhatAShaderPainted)
{
	const TextureHandle image = device->createTexture(describe(Format::RGBA8Unorm, 8, 8));
	TextureDesc targetDesc = describe(Format::RGBA8Unorm, 8, 8);
	targetDesc.usage = TextureUsage::RenderTarget;
	const TextureHandle target = device->createTexture(targetDesc);
	const std::optional<ShaderBytecode> vertex = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, "FullScreen", ShaderStage::Vertex);
	const std::optional<ShaderBytecode> pixel = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, "Sampling", ShaderStage::Pixel);
	ASSERT_TRUE(vertex.has_value() && pixel.has_value());
	lattice::rhi::PipelineDesc desc;
	desc.vertexShader = &*vertex;
	desc.pixelShader = &*pixel;
	desc.renderTargetFormat = Format::RGBA8Unorm;
	const lattice::rhi::PipelineHandle show = device->createPipeline(desc);
	const ComputePipelineHandle paint = pipeline("Paint");
	const lattice::rhi::SamplerHandle sampler = device->createSampler({ lattice::rhi::Filter::Nearest, lattice::rhi::Filter::Nearest });

	ReadbackHandle readback;
	frame([&] {
		list->barrier(image, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		list->setComputePipeline(paint);
		list->setConstants(0, std::array<float, 4>{ 1.0f });
		list->setStorageTexture(1, image);
		list->dispatch(1);
		list->barrier(image, ResourceState::ShaderWrite, ResourceState::ShaderRead);
		list->setRenderTarget(target);
		list->setViewport({ 0, 0, 8, 8 });
		list->setScissor({ 0, 0, 8, 8 });
		list->setPipeline(show);
		list->setTexture(0, image);
		list->setSampler(0, sampler);
		list->draw(3);
		list->barrier(target, ResourceState::RenderTarget, ResourceState::CopySource);
		readback = list->readTexture(target);
	});
	const std::vector<Color> pixels = take<Color>(readback);
	ASSERT_EQ(pixels.size(), 64u);
	EXPECT_EQ(pixels[0], (Color{ 0, 0, 255, 255 }));
	EXPECT_EQ(pixels[2 * 8 + 5], (Color{ 5, 2, 255, 255 }));
}

TEST_F(D3D12StorageTexture, ItKeepsItsStateFromOneFrameToTheNext)
{
	const TextureHandle image = device->createTexture(describe(Format::RGBA8Unorm, 8, 8));
	const ComputePipelineHandle paint = pipeline("Paint");
	frame([&] {
		list->barrier(image, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		list->setComputePipeline(paint);
		list->setConstants(0, std::array<float, 4>{ 1.0f });
		list->setStorageTexture(1, image);
		list->dispatch(1);
	});
	ReadbackHandle readback;
	frame([&] { readback = readWritten(image); });	// still in ShaderWrite, unlike a buffer
	EXPECT_EQ(take<Color>(readback).back(), (Color{ 7, 7, 255, 255 }));
}

// --- Refused bindings ---

TEST_F(D3D12StorageTexture, AWrongTextureIsNotSet)
{
	const TextureHandle image = device->createTexture(describe(Format::RGBA8Unorm, 8, 8, 2));
	TextureDesc targetDesc = describe(Format::RGBA8Unorm, 8, 8);
	targetDesc.usage = TextureUsage::RenderTarget;
	const TextureHandle target = device->createTexture(targetDesc);
	frame([&] {
		list->setStorageTexture(8, image);
		expectError("slot u8: the last slot is u7");
		list->setStorageTexture(0, {});
		expectError("slot u0 of a texture that is null or destroyed");
		list->setStorageTexture(0, target);
		expectError("slot u0 of a texture that is not a storage texture");
		list->setStorageTexture(0, image, 2);
		expectError("slot u0 of level 2 of a texture that has 2");
	});
}

TEST_F(D3D12StorageTexture, ABufferAndATextureTakeEachOthersPlace)
{
	const TextureHandle image = device->createTexture(describe(Format::RGBA8Unorm, 8, 8));
	lattice::rhi::BufferDesc bufferDesc;
	bufferDesc.usage = lattice::rhi::BufferUsage::Storage;
	bufferDesc.size = 16;
	bufferDesc.stride = 4;
	const lattice::rhi::BufferHandle buffer = device->createBuffer(bufferDesc);
	const ComputePipelineHandle paint = pipeline("Paint");
	frame([&] {
		list->barrier(image, ResourceState::ShaderRead, ResourceState::ShaderWrite);
		list->setComputePipeline(paint);
		list->setConstants(0, std::array<float, 4>{ 1.0f });
		list->dispatch(1);
		expectError("Dispatch skipped: the pipeline uses u1, and its texture was not set with setStorageTexture");
		list->setStorageTexture(1, image);
		list->setStorageBuffer(1, buffer);
		list->dispatch(1);
		expectError("u1, and its texture was not set");
		list->setStorageTexture(1, image);
		list->dispatch(1);
		device->destroy(image);
	});
}

// --- Cubes (ADR-0025, step 1) ---

namespace {
	using Vec4 = std::array<float, 4>;

	// The direction of a point of a face, u and v going from -1 to 1, right and down. The same table in the
	// documents of D3D12, Vulkan and OpenGL.
	Vec4 directionOf(std::uint32_t face, float u, float v, float level = 0.0f)
	{
		switch (face) {
		case 0:  return { 1.0f, -v, -u, level };
		case 1:  return { -1.0f, -v, u, level };
		case 2:  return { u, 1.0f, v, level };
		case 3:  return { u, -1.0f, -v, level };
		case 4:  return { u, -v, 1.0f, level };
		default: return { -u, -v, -1.0f, level };
		}
	}

	class D3D12CubeTexture : public D3D12StorageTexture {
	protected:
		static TextureDesc describeCube(std::uint32_t size, std::uint32_t levelCount = 1, Format format = Format::RGBA16Float)
		{
			TextureDesc desc = describe(format, size, size, levelCount);
			desc.isCube = true;
			return desc;
		}

		// A cube filled by Faces.cs.hlsl, left in the ShaderRead state.
		TextureHandle paintedCube(std::uint32_t size, std::uint32_t levelCount)
		{
			const TextureHandle cube = device->createTexture(describeCube(size, levelCount));
			const ComputePipelineHandle faces = pipeline("Faces");
			frame([&] {
				list->barrier(cube, ResourceState::ShaderRead, ResourceState::ShaderWrite);
				list->setComputePipeline(faces);
				for (std::uint32_t level = 0; level < levelCount; ++level) {
					list->setConstants(0, Vec4{ static_cast<float>(level) });
					list->setStorageTexture(1, cube, level);
					list->dispatch((size + 3) / 4, (size + 3) / 4);
				}
				list->barrier(cube, ResourceState::ShaderWrite, ResourceState::ShaderRead);
			});
			return cube;
		}

		lattice::rhi::BufferHandle buffer(const std::vector<Vec4>& values)
		{
			lattice::rhi::BufferDesc desc;
			desc.usage = lattice::rhi::BufferUsage::Storage;
			desc.size = values.size() * sizeof(Vec4);
			desc.stride = sizeof(Vec4);
			desc.initialData = values.data();
			desc.name = "Directions test";
			return device->createBuffer(desc);
		}

		std::vector<Vec4> read(TextureHandle cube, const std::vector<Vec4>& directions, lattice::rhi::Filter filter)
		{
			lattice::rhi::SamplerDesc samplerDesc;
			samplerDesc.filter = filter;
			samplerDesc.mipFilter = lattice::rhi::Filter::Nearest;
			const lattice::rhi::SamplerHandle sampler = device->createSampler(samplerDesc);
			const lattice::rhi::BufferHandle asked = buffer(directions);
			const lattice::rhi::BufferHandle found = buffer(std::vector<Vec4>(directions.size()));
			const ComputePipelineHandle reading = pipeline("Directions");
			ReadbackHandle readback;
			frame([&] {
				list->setComputePipeline(reading);
				list->setBuffer(0, asked);
				list->setTexture(23, cube);
				list->setSampler(0, sampler);
				list->setStorageBuffer(0, found);
				list->dispatch(static_cast<std::uint32_t>(directions.size() + 63) / 64);
				list->barrier(found, ResourceState::ShaderWrite, ResourceState::CopySource);
				readback = list->readBuffer(found, 0, static_cast<std::uint32_t>(directions.size() * sizeof(Vec4)));
			});
			return take<Vec4>(readback);
		}
	};
}

TEST_F(D3D12CubeTexture, HasSixFacesAndAViewPerLevel)
{
	for (const Format format : kFormats) {
		const lattice::d3d12::Texture* texture = device->texture(device->createTexture(describeCube(16, 5, format)));
		ASSERT_NE(texture, nullptr);
		EXPECT_TRUE(texture->isCube);
		EXPECT_EQ(texture->resource->GetDesc().DepthOrArraySize, 6u);
		EXPECT_EQ(texture->uavs.size(), 5u);
		EXPECT_NE(texture->srv.ptr, 0u);
	}
}

TEST_F(D3D12CubeTexture, EachPixelIsFoundInItsDirection)
{
	constexpr std::uint32_t kSize = 8;
	const TextureHandle cube = paintedCube(kSize, 4);
	std::vector<Vec4> directions;
	std::vector<Vec4> expected;
	for (std::uint32_t level = 0; level < 4; ++level) {
		const std::uint32_t side = kSize >> level;
		for (std::uint32_t face = 0; face < 6; ++face)
			for (std::uint32_t y = 0; y < side; ++y)
				for (std::uint32_t x = 0; x < side; ++x) {
					const auto place = [&](std::uint32_t pixel) { return (static_cast<float>(pixel) + 0.5f) / static_cast<float>(side) * 2.0f - 1.0f; };
					directions.push_back(directionOf(face, place(x), place(y), static_cast<float>(level)));
					expected.push_back({ static_cast<float>(face), static_cast<float>(x), static_cast<float>(y), static_cast<float>(level) });
				}
	}
	const std::vector<Vec4> found = read(cube, directions, lattice::rhi::Filter::Nearest);
	ASSERT_EQ(found.size(), expected.size());
	for (std::size_t i = 0; i < found.size(); ++i)
		ASSERT_EQ(found[i], expected[i]) << i;
}

TEST_F(D3D12CubeTexture, TheFilterGoesAcrossTheEdges)
{
	const TextureHandle cube = paintedCube(4, 1);
	// The middle of an edge: half of each face. Between +X and +Z, the first column of one and the last of the
	// other; between +X and -Y, their last row and their last column.
	const std::vector<Vec4> found = read(cube, { { 1.0f, 0.0f, 1.0f, 0.0f }, { 1.0f, -1.0f, 0.0f, 0.0f } }, lattice::rhi::Filter::Linear);
	ASSERT_EQ(found.size(), 2u);
	const std::array<Vec4, 2> expected{ { { 2.0f, 1.5f, 1.5f, 0.0f }, { 1.5f, 2.25f, 2.25f, 0.0f } } };
	for (std::size_t i = 0; i < 2; ++i)
		for (std::size_t c = 0; c < 4; ++c)
			EXPECT_NEAR(found[i][c], expected[i][c], 0.05f) << i << ", " << c;
}

TEST_F(D3D12CubeTexture, OnlySquareStorageTexturesAreCubes)
{
	TextureDesc desc = describeCube(8);
	desc.height = 4;
	EXPECT_TRUE(device->createTexture(desc).isNull());
	expectError("a cube must be a storage texture with square faces, not 8x4");
	desc = describeCube(8);
	desc.usage = TextureUsage::RenderTarget;
	EXPECT_TRUE(device->createTexture(desc).isNull());
	expectError("a cube must be a storage texture");
}

TEST_F(D3D12CubeTexture, ACubeAndAFlatTextureAreNotMixedUp)
{
	const TextureHandle cube = device->createTexture(describeCube(4));
	const TextureHandle flat = device->createTexture(describe(Format::RGBA16Float, 4, 4));
	const lattice::rhi::SamplerHandle sampler = device->createSampler({});
	const lattice::rhi::BufferHandle numbers = buffer({ {} });
	const ComputePipelineHandle faces = pipeline("Faces");
	const ComputePipelineHandle paint = pipeline("Paint");
	const ComputePipelineHandle reading = pipeline("Directions");
	frame([&] {
		list->setConstants(0, Vec4{});
		list->setComputePipeline(faces);
		list->setStorageTexture(1, flat);
		list->dispatch(1);
		expectError("the pipeline writes a cube at u1, and its texture is flat");
		list->setComputePipeline(paint);
		list->setStorageTexture(1, cube);
		list->dispatch(1);
		expectError("the pipeline writes a flat texture at u1, and its texture is a cube");
		list->setComputePipeline(reading);
		list->setBuffer(0, numbers);
		list->setStorageBuffer(0, numbers);
		list->setSampler(0, sampler);
		list->setTexture(23, flat);
		list->dispatch(1);
		expectError("the pipeline reads a cube at t23, and its texture is flat");
	});
}
