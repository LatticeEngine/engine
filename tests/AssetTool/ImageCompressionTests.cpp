#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "AssetTool/ImageCompression.h"
#include "Image/Image.h"
#include "RHI/Format.h"

// ADR-0026, section 5: the formats and the sizes of compressed images. No GPU needed; their pixels are
// checked by D3D12RHI/SampledTextureTests.cpp, which reads them with one.

namespace {
	using lattice::asset::MotifTexture;
	using lattice::assettool::ImageContent;
	using lattice::assettool::compressImage;
	using lattice::assettool::prepareImage;
	using lattice::image::ColorSpace;
	using lattice::image::Image;
	using lattice::rhi::Format;

	// Every pixel is different.
	Image gradient(std::uint32_t width, std::uint32_t height, ColorSpace colorSpace)
	{
		Image image{ width, height, colorSpace, {} };
		std::vector<std::byte>& pixels = image.levels.emplace_back();
		for (std::uint32_t y = 0; y < height; ++y)
			for (std::uint32_t x = 0; x < width; ++x)
				for (const std::uint32_t channel : { x * 3, y * 5, x + y, 255u })
					pixels.push_back(static_cast<std::byte>(channel & 0xFF));
		return image;
	}
}

TEST(AssetToolCompression, TheFormatFollowsTheContent)
{
	EXPECT_EQ(compressImage(prepareImage(gradient(8, 8, ColorSpace::Srgb))).format, Format::BC7UnormSrgb);
	EXPECT_EQ(compressImage(prepareImage(gradient(8, 8, ColorSpace::Linear))).format, Format::BC7Unorm);
	const Image normals = prepareImage(gradient(8, 8, ColorSpace::Linear), { .content = ImageContent::Normals });
	EXPECT_EQ(compressImage(normals, ImageContent::Normals).format, Format::BC5Unorm);
}

TEST(AssetToolCompression, EachLevelHasItsBlocks)
{
	const MotifTexture image = compressImage(prepareImage(gradient(12, 4, ColorSpace::Srgb)));
	EXPECT_EQ(image.width, 12u);
	EXPECT_EQ(image.height, 4u);
	ASSERT_EQ(image.levels.size(), 4u);	// 12 x 4, 6 x 2, 3 x 1, 1 x 1
	const std::array<std::size_t, 4> blocks{ 3, 2, 1, 1 };
	for (std::size_t level = 0; level < 4; ++level)
		EXPECT_EQ(image.levels[level].size(), blocks[level] * 16) << level;
}

TEST(AssetToolCompression, TheSameImageGivesTheSameBytes)
{
	// The threads do not finish in the same order each time.
	const Image image = prepareImage(gradient(128, 128, ColorSpace::Srgb));
	const MotifTexture first = compressImage(image);
	for (int i = 0; i < 5; ++i)
		EXPECT_EQ(compressImage(image).levels, first.levels);
	EXPECT_EQ(compressImage(image).hash, first.hash);
	// The same bytes read another way are another image.
	Image other = image;
	other.levels[0][0] ^= std::byte{ 0x80 };
	EXPECT_NE(compressImage(other).hash, first.hash);
}

TEST(AssetToolCompression, ABlockOnlyDependsOnItsPixels)
{
	// The second half of the image is the first one again: a block out of place shows.
	Image image = gradient(16, 8, ColorSpace::Linear);
	image.height = 16;
	image.levels[0].resize(16 * 16 * 4);
	std::copy_n(image.levels[0].begin(), 16 * 8 * 4, image.levels[0].begin() + 16 * 8 * 4);
	const std::vector<std::byte> blocks = compressImage(image).levels[0];
	const auto middle = blocks.begin() + static_cast<std::ptrdiff_t>(blocks.size() / 2);
	EXPECT_TRUE(std::equal(blocks.begin(), middle, middle));
	EXPECT_FALSE(std::equal(blocks.begin(), blocks.begin() + 16, blocks.begin() + 16));
}
