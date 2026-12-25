#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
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
#include "Math/Vector.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Sampler.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"

// ADR-0021, step 1: textures the GPU draws into, then reads.
//
//   desc.usage = TextureUsage::RenderTarget      created in the RenderTarget state
//   list.barrier(texture, ResourceState::RenderTarget, ResourceState::ShaderRead)
//   list.setTexture(0, texture)
//
// Also draws without a vertex buffer. The debug layer must stay silent. These tests need a GPU that
// runs Direct3D 12; on a machine without one (CI), they are skipped, except the first one.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Vec4;
	using lattice::rhi::Format;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::TextureDesc;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::TextureLevel;
	using lattice::rhi::TextureUsage;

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

	// The value of a 16-bit float. Enough for these tests: no infinity, no NaN.
	float fromHalf(std::uint16_t half)
	{
		const int exponent = (half >> 10) & 0x1F;
		const float mantissa = static_cast<float>(half & 0x3FF) / 1024.0f;
		const float value = exponent == 0 ? std::ldexp(mantissa, -14) : std::ldexp(1.0f + mantissa, exponent - 15);
		return (half & 0x8000) != 0 ? -value : value;
	}

	// Pixel (x, y) of an RGBA16Float image.
	Vec4 pixelAt(const ReadbackData& data, std::uint32_t x, std::uint32_t y)
	{
		std::uint16_t half[4];
		std::memcpy(half, data.pixels.data() + (static_cast<std::size_t>(y) * data.width + x) * 8, sizeof(half));
		return Vec4(fromHalf(half[0]), fromHalf(half[1]), fromHalf(half[2]), fromHalf(half[3]));
	}

	ShaderBytecode load(std::string_view name, ShaderStage stage)
	{
		std::optional<ShaderBytecode> shader = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, name, stage);
		return shader ? std::move(*shader) : ShaderBytecode{};
	}

	class D3D12RenderTarget : public ::testing::Test {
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
			// Missing in Release: the messages are then not checked.
			if (SUCCEEDED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&_messages))))
				_messages->ClearStoredMessages();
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

		static TextureDesc targetDesc(Format format = Format::RGBA16Float, std::uint32_t width = 20, std::uint32_t height = 10)
		{
			TextureDesc desc;
			desc.usage = TextureUsage::RenderTarget;
			desc.format = format;
			desc.width = width;
			desc.height = height;
			desc.name = "Test target";
			return desc;
		}

		// A pipeline without vertex attributes: FullScreen.vs makes the triangle.
		PipelineHandle fullScreen(std::string_view pixelName, Format format)
		{
			const ShaderBytecode vertex = load("FullScreen", ShaderStage::Vertex);
			const ShaderBytecode pixel = load(pixelName, ShaderStage::Pixel);
			lattice::rhi::PipelineDesc desc;
			desc.vertexShader = &vertex;
			desc.pixelShader = &pixel;
			desc.renderTargetFormat = format;
			desc.name = pixelName;
			return device->createPipeline(desc);
		}

		void beginFrame()
		{
			device->beginFrame();
			list->begin();
		}
		void endFrame()
		{
			list->end();
			device->submit(*list);
			device->endFrame();
		}

		void target(TextureHandle texture, std::uint32_t width = 20, std::uint32_t height = 10)
		{
			list->setRenderTarget(texture);
			list->setViewport({ 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height) });
			list->setScissor({ 0, 0, width, height });
		}

		// The pixels of a texture in the state before, read back at the end of the frame, which it ends.
		std::optional<ReadbackData> finishAndRead(TextureHandle texture, ResourceState before = ResourceState::RenderTarget)
		{
			list->barrier(texture, before, ResourceState::CopySource);
			const ReadbackHandle readback = list->readTexture(texture);
			list->barrier(texture, ResourceState::CopySource, ResourceState::RenderTarget);
			endFrame();
			device->waitIdle();
			return readback.isNull() ? std::nullopt : device->takeReadback(readback);
		}

		// One error, about what, and forgets it.
		void expectError(std::string_view what)
		{
			Logger::getInstance().flush();
			ASSERT_EQ(errors.size(), 1u);
			EXPECT_NE(errors[0].find(what), std::string::npos) << errors[0];
			errors.clear();
		}

		void expectRefused(const TextureDesc& desc, std::string_view what)
		{
			EXPECT_TRUE(device->createTexture(desc).isNull());
			expectError(what);
		}

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel{ Level::Info };
	};
}

TEST(RHIFormat, BytesPerPixel)
{
	static_assert(lattice::rhi::bytesPerPixel(Format::RGBA16Float) == 8);
	EXPECT_EQ(lattice::rhi::bytesPerPixel(Format::Unknown), 0u);
	EXPECT_EQ(lattice::rhi::bytesPerPixel(Format::RGBA8Unorm), 4u);
	EXPECT_EQ(lattice::rhi::bytesPerPixel(Format::RGBA8UnormSrgb), 4u);
	EXPECT_EQ(lattice::rhi::bytesPerPixel(Format::RG32Float), 8u);
	EXPECT_EQ(lattice::rhi::bytesPerPixel(Format::RGB32Float), 12u);
	EXPECT_EQ(lattice::rhi::bytesPerPixel(Format::RGBA32Float), 16u);
	EXPECT_EQ(lattice::rhi::bytesPerPixel(Format::D32Float), 4u);
	EXPECT_EQ(lattice::rhi::bytesPerPixel(Format::RG16Float), 4u);
}

// --- Creation ---

TEST_F(D3D12RenderTarget, HasAViewToDrawAndOneToRead)
{
	for (const Format format : { Format::RGBA16Float, Format::RG16Float, Format::RGBA8Unorm, Format::RGBA8UnormSrgb }) {
		const TextureHandle handle = device->createTexture(targetDesc(format));
		ASSERT_FALSE(handle.isNull());
		const lattice::d3d12::Texture* texture = device->texture(handle);
		ASSERT_NE(texture, nullptr);
		EXPECT_NE(texture->rtv.ptr, 0u);
		EXPECT_NE(texture->srv.ptr, 0u);
		EXPECT_EQ(texture->dsv.ptr, 0u);
		EXPECT_EQ(texture->format, format);
	}
}

TEST_F(D3D12RenderTarget, RefusesAFormatThatCannotBeDrawn)
{
	expectRefused(targetDesc(Format::D32Float), "format of a render target");
	expectRefused(targetDesc(Format::Unknown), "format of a render target");
	expectRefused(targetDesc(Format::RGB32Float), "format of a render target");
}

// ADR-0023: how far each pixel moved, negative numbers included.
TEST_F(D3D12RenderTarget, TwoHalfFloatsAreDrawnAndReadBack)
{
	const TextureHandle texture = device->createTexture(targetDesc(Format::RG16Float));
	const PipelineHandle pipeline = fullScreen("Bright", Format::RG16Float);
	ASSERT_FALSE(texture.isNull());
	ASSERT_FALSE(pipeline.isNull());
	beginFrame();
	target(texture);
	list->setPipeline(pipeline);
	list->draw(3);
	const std::optional<ReadbackData> data = finishAndRead(texture);
	ASSERT_TRUE(data.has_value());
	EXPECT_EQ(data->format, Format::RG16Float);
	ASSERT_EQ(data->pixels.size(), 20u * 10u * 4u);
	const auto value = [&](std::size_t x, std::size_t y, std::size_t channel) {
		std::uint16_t half;
		std::memcpy(&half, data->pixels.data() + (y * 20 + x) * 4 + channel * 2, sizeof(half));
		return fromHalf(half);
	};
	EXPECT_EQ(value(2, 3, 0), 4.0f);
	EXPECT_EQ(value(17, 9, 0), 0.25f);
	EXPECT_EQ(value(2, 3, 1), -1.0f);
}

TEST_F(D3D12RenderTarget, RefusesLevels)
{
	const std::vector<std::byte> pixels(20 * 10 * 8);
	const TextureLevel level{ pixels.data() };
	TextureDesc desc = targetDesc();
	desc.levels = { &level, 1 };
	expectRefused(desc, "takes no levels");
}

TEST_F(D3D12RenderTarget, ASampledTextureCannotBeHdr)
{
	const std::vector<std::byte> pixels(20 * 10 * 8);
	const TextureLevel level{ pixels.data() };
	TextureDesc desc = targetDesc();
	desc.usage = TextureUsage::Sampled;
	desc.levels = { &level, 1 };
	expectRefused(desc, "format of a sampled texture");
}

TEST_F(D3D12RenderTarget, OneMoreThanTheHeapHoldsIsAnError)
{
	std::vector<TextureHandle> targets;
	for (std::uint32_t i = 0; i < lattice::d3d12::Device::kMaxRenderTargets; ++i)
		targets.push_back(device->createTexture(targetDesc(Format::RGBA8Unorm, 4, 4)));
	EXPECT_TRUE(std::none_of(targets.begin(), targets.end(), [](TextureHandle t) { return t.isNull(); }));
	expectRefused(targetDesc(), "all in use");

	// Both views come back once the GPU is done.
	device->destroy(targets.back());
	device->waitIdle();
	EXPECT_FALSE(device->createTexture(targetDesc()).isNull());
}

TEST_F(D3D12RenderTarget, ManyCreationsInARowNeverRunOutOfViews)
{
	for (std::uint32_t i = 0; i < 3 * lattice::d3d12::Device::kMaxRenderTargets; ++i) {
		const TextureHandle texture = device->createTexture(targetDesc(Format::RGBA8Unorm, 4, 4));
		ASSERT_FALSE(texture.isNull()) << i;
		device->destroy(texture);
		device->waitIdle();
	}
}

// --- Drawing and reading ---

TEST_F(D3D12RenderTarget, ClearsToItsColor)
{
	TextureDesc desc = targetDesc();
	desc.clearColor = Vec4(2.5f, 0.125f, 100.0f, 0.5f);
	const TextureHandle texture = device->createTexture(desc);
	beginFrame();
	list->clearRenderTarget(texture, desc.clearColor);
	const std::optional<ReadbackData> data = finishAndRead(texture);
	ASSERT_TRUE(data.has_value());
	EXPECT_EQ(data->format, Format::RGBA16Float);
	ASSERT_EQ(data->pixels.size(), 20u * 10u * 8u);
	EXPECT_EQ(pixelAt(*data, 0, 0), desc.clearColor);
	EXPECT_EQ(pixelAt(*data, 19, 9), desc.clearColor);
}

TEST_F(D3D12RenderTarget, KeepsColorsAboveOneAndBelowZero)
{
	const PipelineHandle bright = fullScreen("Bright", Format::RGBA16Float);
	const TextureHandle texture = device->createTexture(targetDesc());
	ASSERT_FALSE(bright.isNull());
	beginFrame();
	target(texture);
	list->setPipeline(bright);
	list->draw(3);
	const std::optional<ReadbackData> data = finishAndRead(texture);
	ASSERT_TRUE(data.has_value());
	for (std::uint32_t y = 0; y < 10; ++y) {
		const float row = (static_cast<float>(y) + 0.5f) / 10.0f;	// the centre of the pixel
		for (std::uint32_t x = 0; x < 20; ++x) {
			const Vec4 pixel = pixelAt(*data, x, y);
			EXPECT_EQ(pixel.x, x < 10 ? 4.0f : 0.25f) << x << ", " << y;
			EXPECT_EQ(pixel.y, -1.0f) << x << ", " << y;
			EXPECT_NEAR(pixel.z, row, 0.001f) << x << ", " << y;
		}
	}
}

TEST_F(D3D12RenderTarget, IsReadByASecondDraw)
{
	const PipelineHandle bright = fullScreen("Bright", Format::RGBA16Float);
	const PipelineHandle copy = fullScreen("Sampling", Format::RGBA8Unorm);
	const TextureHandle hdr = device->createTexture(targetDesc());
	const TextureHandle screen = device->createTexture(targetDesc(Format::RGBA8Unorm));
	const lattice::rhi::SamplerHandle sampler = device->createSampler({ lattice::rhi::Filter::Nearest, lattice::rhi::Filter::Nearest });

	// Several frames: the target goes back to being drawn each time.
	for (int frame = 0; frame < 3; ++frame) {
		beginFrame();
		target(hdr);
		list->setPipeline(bright);
		list->draw(3);
		list->barrier(hdr, ResourceState::RenderTarget, ResourceState::ShaderRead);

		target(screen);
		list->setPipeline(copy);
		list->setTexture(0, hdr);
		list->setSampler(0, sampler);
		list->draw(3);
		list->barrier(hdr, ResourceState::ShaderRead, ResourceState::RenderTarget);

		const std::optional<ReadbackData> data = finishAndRead(screen);
		ASSERT_TRUE(data.has_value());
		// 8 bits keep [0, 1]: 4 becomes 255, -1 becomes 0.
		EXPECT_EQ(std::to_integer<int>(data->pixels[0]), 255);
		EXPECT_EQ(std::to_integer<int>(data->pixels[1]), 0);
		EXPECT_EQ(std::to_integer<int>(data->pixels[19 * 4]), 64);
		EXPECT_EQ(std::to_integer<int>(data->pixels[9 * 20 * 4 + 2]), 242);	// 0.95: the last row
	}
}

TEST_F(D3D12RenderTarget, CanBeReadBackFromTheShaderState)
{
	const TextureHandle texture = device->createTexture(targetDesc());
	beginFrame();
	list->clearRenderTarget(texture, Vec4(0.0f, 0.0f, 0.0f, 1.0f));
	list->barrier(texture, ResourceState::RenderTarget, ResourceState::ShaderRead);
	EXPECT_TRUE(finishAndRead(texture, ResourceState::ShaderRead).has_value());
}

TEST_F(D3D12RenderTarget, DestroyedWhileAFrameUsesIt)
{
	for (int frame = 0; frame < 4; ++frame) {
		const TextureHandle texture = device->createTexture(targetDesc());
		beginFrame();
		list->clearRenderTarget(texture, Vec4(0.0f, 0.0f, 0.0f, 1.0f));
		endFrame();
		device->destroy(texture);
	}
}

// --- What a draw refuses ---

TEST_F(D3D12RenderTarget, APipelineOfAnotherFormatIsSkipped)
{
	const PipelineHandle bright = fullScreen("Bright", Format::RGBA16Float);
	const TextureHandle texture = device->createTexture(targetDesc(Format::RGBA8Unorm));
	beginFrame();
	list->clearRenderTarget(texture, Vec4(0.0f, 0.0f, 0.0f, 1.0f));
	target(texture);
	list->setPipeline(bright);
	list->draw(3);
	const std::optional<ReadbackData> data = finishAndRead(texture);
	expectError("renderTargetFormat");
	ASSERT_TRUE(data.has_value());
	EXPECT_EQ(std::to_integer<int>(data->pixels[0]), 0);
}

TEST_F(D3D12RenderTarget, ADrawWithoutATargetIsSkipped)
{
	const PipelineHandle bright = fullScreen("Bright", Format::RGBA16Float);
	beginFrame();
	list->setPipeline(bright);
	list->draw(3);
	endFrame();
	expectError("no render target");
}
