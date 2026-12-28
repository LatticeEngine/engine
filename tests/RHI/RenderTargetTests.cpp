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
#include "Support/DeviceTest.h"

// ADR-0021, step 1: textures the GPU draws into, then reads.
//
//   desc.usage = TextureUsage::RenderTarget      created in the RenderTarget state
//   list.barrier(texture, ResourceState::RenderTarget, ResourceState::ShaderRead)
//   list.setTexture(0, texture)
//
// Also draws without a vertex buffer. The validation layer must stay silent. The tests of drawing
// run on each backend.

namespace {
	using lattice::tests::DeviceTest;
	using lattice::Logger;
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

	class GpuRenderTarget : public DeviceTest {
	protected:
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

TEST_P(GpuRenderTarget, RefusesAFormatThatCannotBeDrawn)
{
	expectRefused(targetDesc(Format::D32Float), "format of a render target");
	expectRefused(targetDesc(Format::Unknown), "format of a render target");
	expectRefused(targetDesc(Format::RGB32Float), "format of a render target");
}

// ADR-0023: how far each pixel moved, negative numbers included.
TEST_P(GpuRenderTarget, TwoHalfFloatsAreDrawnAndReadBack)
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

TEST_P(GpuRenderTarget, RefusesLevels)
{
	const std::vector<std::byte> pixels(20 * 10 * 8);
	const TextureLevel level{ pixels.data() };
	TextureDesc desc = targetDesc();
	desc.levels = { &level, 1 };
	expectRefused(desc, "takes no levels");
}

TEST_P(GpuRenderTarget, ASampledTextureCannotBeHdr)
{
	const std::vector<std::byte> pixels(20 * 10 * 8);
	const TextureLevel level{ pixels.data() };
	TextureDesc desc = targetDesc();
	desc.usage = TextureUsage::Sampled;
	desc.levels = { &level, 1 };
	expectRefused(desc, "format of a sampled texture");
}

// --- Drawing and reading ---

TEST_P(GpuRenderTarget, ClearsToItsColor)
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

TEST_P(GpuRenderTarget, KeepsColorsAboveOneAndBelowZero)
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

TEST_P(GpuRenderTarget, IsReadByASecondDraw)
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

TEST_P(GpuRenderTarget, BlueFirstIsOnlySeenInTheBytes)
{
	// ADR-0027, section 4: the back buffer of many Vulkan drivers.
	const PipelineHandle bright = fullScreen("Bright", Format::BGRA8UnormSrgb);
	const PipelineHandle copy = fullScreen("Sampling", Format::RGBA16Float);
	const TextureHandle image = device->createTexture(targetDesc(Format::BGRA8UnormSrgb));
	const TextureHandle read = device->createTexture(targetDesc());
	const lattice::rhi::SamplerHandle sampler = device->createSampler({ lattice::rhi::Filter::Nearest, lattice::rhi::Filter::Nearest });
	ASSERT_FALSE(bright.isNull() || copy.isNull() || image.isNull() || read.isNull());

	beginFrame();
	target(image);
	list->setPipeline(bright);
	list->draw(3);
	const std::optional<ReadbackData> data = finishAndRead(image);
	ASSERT_TRUE(data.has_value());
	EXPECT_EQ(data->format, Format::BGRA8UnormSrgb);
	ASSERT_EQ(data->pixels.size(), 20u * 10u * 4u);
	// The last pixel: 0.25 in red, nothing in green, 0.95 in blue, written as sRGB.
	const std::byte* last = data->pixels.data() + data->pixels.size() - 4;
	EXPECT_NEAR(std::to_integer<int>(last[0]), 249, 1);	// blue
	EXPECT_EQ(std::to_integer<int>(last[1]), 0);
	EXPECT_NEAR(std::to_integer<int>(last[2]), 137, 1);	// red
	EXPECT_EQ(std::to_integer<int>(last[3]), 255);

	// A shader finds red in r, and linear numbers.
	beginFrame();
	list->barrier(image, ResourceState::RenderTarget, ResourceState::ShaderRead);
	target(read);
	list->setPipeline(copy);
	list->setTexture(0, image);
	list->setSampler(0, sampler);
	list->draw(3);
	const std::optional<ReadbackData> linear = finishAndRead(read);
	ASSERT_TRUE(linear.has_value());
	const Vec4 pixel = pixelAt(*linear, 19, 9);
	EXPECT_NEAR(pixel.x, 0.25f, 0.005f);
	EXPECT_EQ(pixel.y, 0.0f);
	EXPECT_NEAR(pixel.z, 0.95f, 0.01f);
}

TEST_P(GpuRenderTarget, CanBeReadBackFromTheShaderState)
{
	const TextureHandle texture = device->createTexture(targetDesc());
	beginFrame();
	list->clearRenderTarget(texture, Vec4(0.0f, 0.0f, 0.0f, 1.0f));
	list->barrier(texture, ResourceState::RenderTarget, ResourceState::ShaderRead);
	EXPECT_TRUE(finishAndRead(texture, ResourceState::ShaderRead).has_value());
}

TEST_P(GpuRenderTarget, DestroyedWhileAFrameUsesIt)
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

TEST_P(GpuRenderTarget, APipelineOfAnotherFormatIsSkipped)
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

TEST_P(GpuRenderTarget, ADrawWithoutVerticesStartsFromZero)
{
	// ADR-0027, section 4: SV_VertexID would not have the same values on every API.
	const PipelineHandle bright = fullScreen("Bright", Format::RGBA16Float);
	const TextureHandle texture = device->createTexture(targetDesc());
	beginFrame();
	list->clearRenderTarget(texture, Vec4(0.0f, 0.0f, 0.0f, 1.0f));
	target(texture);
	list->setPipeline(bright);
	list->draw(3, 3);
	expectError("starts from vertex 3, it must be 0");
	const std::optional<ReadbackData> data = finishAndRead(texture);
	ASSERT_TRUE(data.has_value());
	EXPECT_EQ(pixelAt(*data, 0, 0), Vec4(0.0f, 0.0f, 0.0f, 1.0f));	// nothing was drawn
}

TEST_P(GpuRenderTarget, ADrawWithoutATargetIsSkipped)
{
	const PipelineHandle bright = fullScreen("Bright", Format::RGBA16Float);
	beginFrame();
	list->setPipeline(bright);
	list->draw(3);
	endFrame();
	expectError("no render target");
}

LATTICE_TEST_ON_EACH_BACKEND(GpuRenderTarget);
