#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>

#include "Logging/Logger.h"
#include "Math/Vector.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"
#include "Support/DeviceTest.h"

// ADR-0029, section 7: blending.
//
//   desc.blendMode = BlendMode::Premultiplied      new + old * (1 - new alpha)
//
// Each test clears a small texture, draws colours over the whole of it, and reads a pixel back. These tests run on each backend.

namespace {
	using lattice::math::Vec4;
	using lattice::rhi::BlendMode;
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

	constexpr std::uint32_t kSize = 4;
	const Vec4 kBlue(0.0f, 0.0f, 1.0f, 1.0f);

	class GpuBlend : public lattice::tests::DeviceTest {
	protected:
		// Direct3D 12 clears faster to the colour given at the creation. It does not matter here.
		GpuBlend() { allowMessage("The clear values do not match"); }

		PipelineHandle makePipeline(BlendMode mode, Format format)
		{
			const ShaderBytecode vertex = load("FullScreen", ShaderStage::Vertex);
			const ShaderBytecode pixel = load("Tint", ShaderStage::Pixel);
			PipelineDesc desc;
			desc.vertexShader = &vertex;
			desc.pixelShader = &pixel;
			desc.renderTargetFormat = format;
			desc.blendMode = mode;
			desc.name = "Blend test";
			return device->createPipeline(desc);
		}

		// A pixel of a texture cleared to background, once colors are drawn over it, in order. From 0 to 1, as it is stored.
		Vec4 draw(BlendMode mode, const Vec4& background, std::initializer_list<Vec4> colors, Format format = Format::RGBA8Unorm)
		{
			const PipelineHandle pipeline = makePipeline(mode, format);
			TextureDesc desc;
			desc.usage = lattice::rhi::TextureUsage::RenderTarget;
			desc.format = format;
			desc.width = kSize;
			desc.height = kSize;
			desc.name = "Blend target";
			const TextureHandle texture = device->createTexture(desc);
			if (pipeline.isNull() || texture.isNull())
				return {};

			device->beginFrame();
			list->begin();
			list->clearRenderTarget(texture, background);
			list->setRenderTarget(texture);
			list->setViewport({ 0.0f, 0.0f, static_cast<float>(kSize), static_cast<float>(kSize) });
			list->setScissor({ 0, 0, kSize, kSize });
			list->setPipeline(pipeline);
			for (const Vec4& color : colors) {
				list->setConstants(0, color);
				list->draw(3);
			}
			list->barrier(texture, ResourceState::RenderTarget, ResourceState::CopySource);
			const ReadbackHandle readback = list->readTexture(texture);
			list->barrier(texture, ResourceState::CopySource, ResourceState::RenderTarget);
			list->end();
			device->submit(*list);
			device->endFrame();
			device->waitIdle();
			const std::optional<ReadbackData> data = device->takeReadback(readback);
			device->destroy(texture);
			device->destroy(pipeline);
			if (!data) {
				ADD_FAILURE() << "nothing was read back";
				return {};
			}
			std::array<float, 4> pixel{};
			for (std::size_t i = 0; i < pixel.size(); ++i)
				pixel[i] = static_cast<float>(std::to_integer<int>(data->pixels.at(i))) / 255.0f;
			return Vec4(pixel[0], pixel[1], pixel[2], pixel[3]);
		}
	};

	// Two steps of 8 bits: the rounding of each GPU.
	void expectColor(const Vec4& color, const Vec4& expected)
	{
		constexpr float kTolerance = 2.01f / 255.0f;
		EXPECT_NEAR(color.x, expected.x, kTolerance) << "red";
		EXPECT_NEAR(color.y, expected.y, kTolerance) << "green";
		EXPECT_NEAR(color.z, expected.z, kTolerance) << "blue";
		EXPECT_NEAR(color.w, expected.w, kTolerance) << "alpha";
	}
}

TEST_P(GpuBlend, ByDefaultTheNewColorReplacesTheOldOne)
{
	EXPECT_EQ(PipelineDesc{}.blendMode, BlendMode::Replace);
	expectColor(draw(BlendMode::Replace, kBlue, { Vec4(0.5f, 0.0f, 0.0f, 0.5f) }), Vec4(0.5f, 0.0f, 0.0f, 0.5f));
}

TEST_P(GpuBlend, ARedGlassOverBlue)
{
	// Half of the blue goes through, and the image stays opaque.
	expectColor(draw(BlendMode::Premultiplied, kBlue, { Vec4(0.5f, 0.0f, 0.0f, 0.5f) }), Vec4(0.5f, 0.0f, 0.5f, 1.0f));
}

TEST_P(GpuBlend, AnOpaqueColorHidesEverything)
{
	expectColor(draw(BlendMode::Premultiplied, kBlue, { Vec4(0.2f, 0.6f, 0.0f, 1.0f) }), Vec4(0.2f, 0.6f, 0.0f, 1.0f));
}

TEST_P(GpuBlend, AnInvisibleColorChangesNothing)
{
	expectColor(draw(BlendMode::Premultiplied, kBlue, { Vec4(0.0f, 0.0f, 0.0f, 0.0f) }), kBlue);
}

TEST_P(GpuBlend, TheLastOneDrawnIsOnTop)
{
	const Vec4 red(0.5f, 0.0f, 0.0f, 0.5f);
	const Vec4 green(0.0f, 0.5f, 0.0f, 0.5f);
	expectColor(draw(BlendMode::Premultiplied, kBlue, { red, green }), Vec4(0.25f, 0.5f, 0.25f, 1.0f));
	expectColor(draw(BlendMode::Premultiplied, kBlue, { green, red }), Vec4(0.5f, 0.25f, 0.25f, 1.0f));
}

// The alpha follows the same rule: two glasses over nothing let a quarter through.
TEST_P(GpuBlend, TheAlphaOfTheImageAddsUp)
{
	const Vec4 glass(0.0f, 0.0f, 0.0f, 0.5f);
	expectColor(draw(BlendMode::Premultiplied, Vec4(0.0f, 0.0f, 0.0f, 0.0f), { glass, glass }), Vec4(0.0f, 0.0f, 0.0f, 0.75f));
}

// What premultiplied alpha adds: a colour without alpha is only light, which hides nothing.
TEST_P(GpuBlend, AColorWithoutAlphaIsAddedLight)
{
	expectColor(draw(BlendMode::Premultiplied, Vec4(0.0f, 0.25f, 0.5f, 1.0f), { Vec4(0.5f, 0.0f, 0.0f, 0.0f) }), Vec4(0.5f, 0.25f, 0.5f, 1.0f));
}

// The back buffer holds sRGB: the GPU blends the light, not the bytes. Half of white over black is stored as 0.735, not 0.5.
TEST_P(GpuBlend, AnSrgbImageIsBlendedAsLight)
{
	expectColor(draw(BlendMode::Premultiplied, Vec4(0.0f, 0.0f, 0.0f, 1.0f), { Vec4(0.5f, 0.5f, 0.5f, 0.5f) }, Format::RGBA8UnormSrgb), Vec4(0.735f, 0.735f, 0.735f, 1.0f));
}

TEST_P(GpuBlend, BlendingNeedsAColorTarget)
{
	const ShaderBytecode vertex = load("FullScreen", ShaderStage::Vertex);
	PipelineDesc desc;
	desc.vertexShader = &vertex;
	desc.depthFormat = Format::D32Float;
	desc.blendMode = BlendMode::Premultiplied;
	desc.name = "Glass without colour";
	EXPECT_TRUE(device->createPipeline(desc).isNull());
	lattice::Logger::getInstance().flush();
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Glass without colour"), std::string::npos) << errors[0];
	EXPECT_NE(errors[0].find("blendMode"), std::string::npos) << errors[0];
	errors.clear();
}

LATTICE_TEST_ON_EACH_BACKEND(GpuBlend);
