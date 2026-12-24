#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

#include "Image/Image.h"
#include "Math/Color.h"

// ADR-0020, section 6: generateMips, each level the average of the one above. No GPU needed.

namespace {
	using lattice::image::ColorSpace;
	using lattice::image::generateMips;
	using lattice::image::Image;

	using Pixel = std::array<int, 4>;

	Image make(std::uint32_t width, std::uint32_t height, ColorSpace colorSpace, const std::vector<Pixel>& pixels)
	{
		Image image;
		image.width = width;
		image.height = height;
		image.colorSpace = colorSpace;
		std::vector<std::byte>& level = image.levels.emplace_back();
		for (const Pixel& pixel : pixels)
			for (const int channel : pixel)
				level.push_back(static_cast<std::byte>(channel));
		return image;
	}
	Image plain(std::uint32_t width, std::uint32_t height, ColorSpace colorSpace, const Pixel& pixel)
	{
		return make(width, height, colorSpace, std::vector<Pixel>(std::size_t{ width } * height, pixel));
	}
	// Greys, opaque.
	Image greys(std::uint32_t width, std::uint32_t height, ColorSpace colorSpace, std::initializer_list<int> values)
	{
		std::vector<Pixel> pixels;
		for (const int value : values)
			pixels.push_back({ value, value, value, 255 });
		return make(width, height, colorSpace, pixels);
	}

	Pixel at(const Image& image, std::size_t level, std::uint32_t x, std::uint32_t y)
	{
		const std::size_t start = (std::size_t{ y } * image.levelWidth(level) + x) * 4;
		Pixel pixel{};
		for (std::size_t i = 0; i < 4; ++i)
			pixel[i] = std::to_integer<int>(image.levels.at(level).at(start + i));
		return pixel;
	}
}

TEST(ImageMips, GoDownToOnePixel)
{
	Image image = plain(256, 64, ColorSpace::Srgb, { 1, 2, 3, 4 });
	generateMips(image);
	ASSERT_EQ(image.levels.size(), 9u);		// 256 to 1
	for (std::size_t level = 0; level < image.levels.size(); ++level)
		EXPECT_EQ(image.levels[level].size(), std::size_t{ image.levelWidth(level) } * image.levelHeight(level) * 4) << level;
	EXPECT_EQ(image.levelWidth(7), 2u);
	EXPECT_EQ(image.levelHeight(7), 1u);	// never less than 1
}

TEST(ImageMips, AnImageOfOnePixelHasNone)
{
	Image image = plain(1, 1, ColorSpace::Srgb, { 9, 8, 7, 6 });
	generateMips(image);
	EXPECT_EQ(image.levels.size(), 1u);
	EXPECT_EQ(at(image, 0, 0, 0), (Pixel{ 9, 8, 7, 6 }));
}

TEST(ImageMips, APlainImageKeepsItsColor)
{
	// Every byte value, through the conversions of each level, on odd sizes.
	for (const ColorSpace colorSpace : { ColorSpace::Srgb, ColorSpace::Linear })
		for (int value = 0; value < 256; ++value) {
			const Pixel color{ value, 255 - value, value, value };
			Image image = plain(7, 5, colorSpace, color);
			generateMips(image);
			for (std::size_t level = 0; level < image.levels.size(); ++level)
				ASSERT_EQ(at(image, level, 0, 0), color) << "level " << level;
		}
}

TEST(ImageMips, LinearDataIsAveragedAsItIs)
{
	Image image = greys(2, 2, ColorSpace::Linear, { 0, 100, 40, 60 });
	generateMips(image);
	EXPECT_EQ(at(image, 1, 0, 0), (Pixel{ 50, 50, 50, 255 }));
}

TEST(ImageMips, ColorsAreAveragedOnLinearValues)
{
	// Half black, half white: half of the light, which is 188 in sRGB. 128 would be too dark.
	Image image = greys(2, 2, ColorSpace::Srgb, { 0, 255, 255, 0 });
	generateMips(image);
	EXPECT_EQ(at(image, 1, 0, 0), (Pixel{ 188, 188, 188, 255 }));
}

TEST(ImageMips, AlphaIsAlwaysLinear)
{
	Image image = make(2, 1, ColorSpace::Srgb, { { 0, 0, 0, 0 }, { 0, 0, 0, 255 } });
	generateMips(image);
	EXPECT_EQ(at(image, 1, 0, 0)[3], 128);
}

TEST(ImageMips, EachPixelCoversItsOwnPart)
{
	// 4 x 2: the left half and the right half.
	Image image = greys(4, 2, ColorSpace::Linear, { 10, 20, 100, 120,
	                                                30, 40, 140, 160 });
	generateMips(image);
	ASSERT_EQ(image.levels.size(), 3u);
	EXPECT_EQ(at(image, 1, 0, 0)[0], 25);
	EXPECT_EQ(at(image, 1, 1, 0)[0], 130);
	EXPECT_EQ(at(image, 2, 0, 0)[0], 78);	// 77.5
}

TEST(ImageMips, AnOddSizeUsesEveryPixel)
{
	// 3 to 1: a third each. The last column would be lost by averaging two pixels only.
	Image three = greys(3, 1, ColorSpace::Linear, { 0, 0, 240 });
	generateMips(three);
	EXPECT_EQ(at(three, 1, 0, 0)[0], 80);

	// 5 to 2: two and a half each, the middle one shared.
	Image five = greys(1, 5, ColorSpace::Linear, { 100, 100, 50, 0, 200 });
	generateMips(five);
	EXPECT_EQ(at(five, 1, 0, 0)[0], 90);	// (100 + 100 + 25) / 2.5
	EXPECT_EQ(at(five, 1, 0, 1)[0], 90);	// (25 + 0 + 200) / 2.5
}

TEST(ImageMips, ReplacesTheLevelsItHad)
{
	Image image = greys(2, 1, ColorSpace::Linear, { 0, 100 });
	image.levels.emplace_back(4, std::byte{ 7 });
	image.levels.emplace_back(4, std::byte{ 7 });
	generateMips(image);
	ASSERT_EQ(image.levels.size(), 2u);
	EXPECT_EQ(at(image, 1, 0, 0)[0], 50);
}

TEST(ImageMips, TheLargestSizeDoesNotOverflow)
{
	Image image = plain(16384, 1, ColorSpace::Linear, { 10, 20, 30, 40 });
	image.levels[0][16383 * 4] = std::byte{ 250 };	// the last pixel counts
	generateMips(image);
	ASSERT_EQ(image.levels.size(), 15u);
	EXPECT_EQ(at(image, 1, 8191, 0)[0], 130);
	EXPECT_NEAR(at(image, 14, 0, 0)[0], 10, 1);	// each level is rounded to a byte
	EXPECT_EQ(at(image, 14, 0, 0)[1], 20);
}
