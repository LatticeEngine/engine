#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/ImageTexture.h"
#include "Image/Image.h"
#include "Logging/Logger.h"
#include "RHI/CommandList.h"
#include "RHI/Format.h"
#include "RHI/Readback.h"
#include "Support/DeviceTest.h"

// ADR-0020, section 6: engine::createTexture, from an image to a texture. These tests run on each backend.

namespace {
	using lattice::tests::DeviceTest;
	using lattice::Logger;
	using lattice::image::ColorSpace;
	using lattice::image::Image;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::TextureHandle;

	class GpuImageTexture : public DeviceTest {
	protected:
		std::optional<ReadbackData> read(TextureHandle texture, std::uint32_t level)
		{
			device->beginFrame();
			list->begin();
			const ReadbackHandle readback = list->readTexture(texture, level);
			list->end();
			device->submit(*list);
			device->endFrame();
			device->waitIdle();
			return readback.isNull() ? std::nullopt : device->takeReadback(readback);
		}

		// Each byte is different from the next one.
		static Image image(std::uint32_t width, std::uint32_t height, ColorSpace colorSpace)
		{
			Image result;
			result.width = width;
			result.height = height;
			result.colorSpace = colorSpace;
			std::vector<std::byte>& level = result.levels.emplace_back();
			for (std::size_t i = 0; i < std::size_t{ width } * height * 4; ++i)
				level.push_back(static_cast<std::byte>((i * 7) & 0xFF));
			return result;
		}
	};
}

TEST_P(GpuImageTexture, HoldsEveryLevelOfTheImage)
{
	Image source = image(20, 12, ColorSpace::Srgb);
	generateMips(source);
	ASSERT_EQ(source.levels.size(), 5u);
	const TextureHandle texture = lattice::engine::createTexture(*device, source, "Test image");
	ASSERT_FALSE(texture.isNull());
	for (std::uint32_t level = 0; level < 5; ++level) {
		const std::optional<ReadbackData> data = read(texture, level);
		ASSERT_TRUE(data.has_value()) << level;
		EXPECT_EQ(data->width, source.levelWidth(level)) << level;
		EXPECT_EQ(data->height, source.levelHeight(level)) << level;
		EXPECT_TRUE(data->pixels == source.levels[level]) << level;
	}
}

TEST_P(GpuImageTexture, TheColorSpacePicksTheFormat)
{
	const TextureHandle color = lattice::engine::createTexture(*device, image(4, 4, ColorSpace::Srgb));
	const TextureHandle data = lattice::engine::createTexture(*device, image(4, 4, ColorSpace::Linear));
	const std::optional<ReadbackData> colorBytes = read(color, 0);
	const std::optional<ReadbackData> dataBytes = read(data, 0);
	ASSERT_TRUE(colorBytes.has_value() && dataBytes.has_value());
	EXPECT_EQ(colorBytes->format, Format::RGBA8UnormSrgb);
	EXPECT_EQ(dataBytes->format, Format::RGBA8Unorm);
}

TEST_P(GpuImageTexture, AnEmptyImageIsRefused)
{
	EXPECT_TRUE(lattice::engine::createTexture(*device, Image{}, "Empty image").isNull());
	Logger::getInstance().flush();
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Empty image"), std::string::npos) << errors[0];
	errors.clear();
}

LATTICE_TEST_ON_EACH_BACKEND(GpuImageTexture);
