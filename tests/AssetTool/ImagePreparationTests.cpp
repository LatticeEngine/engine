#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "AssetTool/ImagePreparation.h"
#include "Image/Image.h"

// ADR-0026, section 5: what the tool does to an image before compressing it. No GPU needed.

namespace {
	using lattice::assettool::ImageContent;
	using lattice::assettool::needsResize;
	using lattice::assettool::prepareImage;
	using lattice::image::ColorSpace;
	using lattice::image::Image;

	using Pixel = std::array<int, 4>;

	// pixel(x, y) gives each pixel.
	template<typename Function>
	Image make(std::uint32_t width, std::uint32_t height, ColorSpace colorSpace, Function pixel)
	{
		Image image{ width, height, colorSpace, {} };
		std::vector<std::byte>& level = image.levels.emplace_back();
		for (std::uint32_t y = 0; y < height; ++y)
			for (std::uint32_t x = 0; x < width; ++x)
				for (const int channel : Pixel(pixel(x, y)))
					level.push_back(static_cast<std::byte>(channel));
		return image;
	}

	Pixel at(const Image& image, std::size_t level, std::uint32_t x, std::uint32_t y)
	{
		const std::size_t start = (std::size_t{ y } * image.levelWidth(level) + x) * 4;
		Pixel pixel{};
		for (std::size_t i = 0; i < 4; ++i)
			pixel[i] = std::to_integer<int>(image.levels.at(level).at(start + i));
		return pixel;
	}

	double visiblePart(const Image& image, std::size_t level, int cutoff)
	{
		const std::vector<std::byte>& pixels = image.levels.at(level);
		std::size_t count = 0;
		for (std::size_t i = 3; i < pixels.size(); i += 4)
			count += std::to_integer<int>(pixels[i]) >= cutoff ? 1u : 0u;
		return static_cast<double>(count) / (static_cast<double>(pixels.size()) / 4.0);
	}
}

// --- Size ---

TEST(AssetToolImage, AMultipleOfFourKeepsItsPixels)
{
	const Image source = make(12, 4, ColorSpace::Srgb, [](auto x, auto y) { return Pixel{ static_cast<int>(x * 20), static_cast<int>(y * 60), 7, 9 }; });
	EXPECT_FALSE(needsResize(source));
	const Image image = prepareImage(source);
	EXPECT_EQ(image.levels.size(), 4u);	// 12, 6, 3, 1
	EXPECT_EQ(image.levels[0], source.levels[0]);
	EXPECT_EQ(image.colorSpace, ColorSpace::Srgb);
}

TEST(AssetToolImage, TheSizeBecomesTheClosestMultipleOfFour)
{
	const auto sizeOf = [](std::uint32_t width, std::uint32_t height) {
		const Image source = make(width, height, ColorSpace::Srgb, [](auto, auto) { return Pixel{ 200, 100, 50, 25 }; });
		EXPECT_EQ(needsResize(source), width % 4 != 0 || height % 4 != 0);
		const Image image = prepareImage(source);
		EXPECT_EQ(image.levels[0].size(), std::size_t{ image.width } * image.height * 4);
		EXPECT_EQ(at(image, 0, image.width - 1, image.height - 1), (Pixel{ 200, 100, 50, 25 }));	// a plain image stays plain
		return std::array{ image.width, image.height };
	};
	EXPECT_EQ(sizeOf(1, 1), (std::array{ 4u, 4u }));
	EXPECT_EQ(sizeOf(5, 6), (std::array{ 4u, 8u }));
	EXPECT_EQ(sizeOf(103, 8), (std::array{ 104u, 8u }));
}

TEST(AssetToolImage, ResizingKeepsTheImageInPlace)
{
	// A slope: at the same place in the image, the same value.
	const Image image = prepareImage(make(101, 4, ColorSpace::Linear, [](auto x, auto) { return Pixel{ static_cast<int>(x * 2), 0, 0, 255 }; }));
	ASSERT_EQ(image.width, 100u);
	for (std::uint32_t x = 1; x < 99; ++x)
		EXPECT_NEAR(at(image, 0, x, 2)[0], ((static_cast<float>(x) + 0.5f) * 1.01f - 0.5f) * 2.0f, 0.51f) << x;
}

// --- Normals ---

TEST(AssetToolImage, NormalsHaveALengthOfOneAtEachLevel)
{
	// Steep slopes, to the left then to the right: their average is much shorter than 1.
	const Image image = prepareImage(make(16, 16, ColorSpace::Linear, [](auto x, auto y) { return Pixel{ x % 2 == 0 ? 26 : 229, y % 8 < 4 ? 128 : 160, 204, 255 }; }),
		{ .content = ImageContent::Normals });
	ASSERT_EQ(image.levels.size(), 5u);
	for (std::size_t level = 0; level < image.levels.size(); ++level)
		for (std::uint32_t y = 0; y < image.levelHeight(level); ++y)
			for (std::uint32_t x = 0; x < image.levelWidth(level); ++x) {
				const Pixel pixel = at(image, level, x, y);
				double square = 0.0;
				for (std::size_t i = 0; i < 3; ++i)
					square += std::pow(pixel[i] / 127.5 - 1.0, 2.0);
				EXPECT_NEAR(std::sqrt(square), 1.0, 0.01) << "level " << level << ", pixel " << x << ", " << y;
			}
	EXPECT_NEAR(at(image, 4, 0, 0)[0], 128, 1);	// left and right cancel out
	EXPECT_GT(at(image, 4, 0, 0)[2], 250);
}

TEST(AssetToolImage, OppositeNormalsGiveAFlatOne)
{
	const Image image = prepareImage(make(4, 4, ColorSpace::Linear, [](auto x, auto) { return x % 2 == 0 ? Pixel{ 0, 127, 127, 255 } : Pixel{ 255, 128, 128, 255 }; }),
		{ .content = ImageContent::Normals });
	EXPECT_GT(at(image, 2, 0, 0)[2], 250);
}

// --- Holes ---

TEST(AssetToolImage, TheLeavesStayInTheDistance)
{
	// Thin wavy blades with soft edges. The average alpha is far below the cutoff.
	const auto leaves = [](auto x, auto y) {
		const double side = std::abs(std::sin(static_cast<double>(x) * 0.9 + 2.0 * std::sin(static_cast<double>(y) * 0.35)));
		return Pixel{ 0, 200, 0, static_cast<int>(255.0 * std::max(0.0, 1.0 - side * 2.2)) };
	};
	const Image source = make(128, 128, ColorSpace::Srgb, leaves);
	const double expected = visiblePart(source, 0, 128);
	ASSERT_NEAR(expected, 0.15, 0.05);

	const Image without = prepareImage(source);
	EXPECT_LT(visiblePart(without, 3, 128), 0.02);	// gone

	const Image with = prepareImage(source, { .alphaCutoff = 0.5f });
	EXPECT_EQ(with.levels[0], source.levels[0]);
	for (std::size_t level = 1; level < with.levels.size(); ++level) {
		// Equal alphas stay equal, so the part is rarely exact: but no other factor would come closer.
		const double error = std::abs(visiblePart(with, level, 128) - expected);
		for (int cutoff = 1; cutoff <= 256; ++cutoff)
			EXPECT_LE(error, std::abs(visiblePart(without, level, cutoff) - expected)) << "level " << level << ", cutoff " << cutoff;
		if (level <= 4)	// down to 8 x 8
			EXPECT_GT(visiblePart(with, level, 128), expected / 2.0) << "level " << level;
	}
	EXPECT_EQ(at(with, 3, 0, 0)[1], at(without, 3, 0, 0)[1]);	// only the alpha changes
}

TEST(AssetToolImage, AnImageWithoutHolesGetsNone)
{
	for (const int alpha : { 255, 128, 0 })
		for (const float cutoff : { 0.0f, 0.3f, 0.5f, 1.0f }) {
			const Image source = make(8, 8, ColorSpace::Srgb, [&](auto, auto) { return Pixel{ 1, 2, 3, alpha }; });
			EXPECT_EQ(prepareImage(source, { .alphaCutoff = cutoff }).levels, prepareImage(source).levels) << alpha << ", " << cutoff;
		}
}
