#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "Image/Image.h"
#include "ImageFiles.h"
#include "Logging/Logger.h"

// ADR-0020, section 6: loadImage, each file format and what is refused. No GPU needed. The files are
// in ImageFiles.h; each test writes its own to the temporary folder.

namespace {
	using namespace lattice::tests;
	using lattice::Logger;
	using lattice::image::ColorSpace;
	using lattice::image::Image;
	using lattice::image::loadImage;
	using lattice::logging::Category;
	using lattice::logging::Level;

	using Pixel = std::array<int, 4>;

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category category, std::string_view msg, std::string_view) override
		{
			if (category == Category::Core && level >= Level::Error)
				_errors.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
	};

	class LoadImageFile : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));

			// A folder per test: two of them can run at the same time.
			folder = std::filesystem::temp_directory_path() / "lattice_tests"
				/ ::testing::UnitTest::GetInstance()->current_test_info()->name();
			std::filesystem::create_directories(folder);
		}

		void TearDown() override
		{
			std::error_code ignored;
			std::filesystem::remove_all(folder, ignored);
			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		std::filesystem::path write(const std::filesystem::path& name, std::span<const std::uint8_t> bytes)
		{
			const std::filesystem::path path = folder / name;
			std::ofstream file(path, std::ios::binary | std::ios::trunc);
			file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
			return path;
		}

		static Pixel at(const Image& image, std::uint32_t x, std::uint32_t y)
		{
			Pixel pixel{};
			for (std::size_t i = 0; i < 4; ++i)
				pixel[i] = std::to_integer<int>(image.levels.at(0).at((std::size_t{ y } * image.width + x) * 4 + i));
			return pixel;
		}

		// The file holds the six pixels of ImageFiles.h; without alpha, they are opaque.
		void expectSixPixels(std::span<const std::uint8_t> bytes, bool hasAlpha)
		{
			const std::optional<Image> image = loadImage(write("image", bytes), ColorSpace::Srgb);
			ASSERT_TRUE(image.has_value());
			ASSERT_EQ(image->width, 3u);
			ASSERT_EQ(image->height, 2u);
			ASSERT_EQ(image->levels.size(), 1u);
			ASSERT_EQ(image->levels[0].size(), 24u);
			const std::array<Pixel, 6> expected{ { { 255, 0, 0, 255 }, { 0, 255, 0, 128 }, { 0, 0, 255, 0 },
			                                       { 10, 20, 30, 40 }, { 50, 60, 70, 80 }, { 200, 210, 220, 230 } } };
			for (std::uint32_t i = 0; i < 6; ++i) {
				Pixel pixel = expected[i];
				if (!hasAlpha)
					pixel[3] = 255;
				EXPECT_EQ(at(*image, i % 3, i / 3), pixel) << i;
			}
			Logger::getInstance().flush();
			EXPECT_TRUE(errors.empty());
		}

		void expectRefused(const std::filesystem::path& path)
		{
			EXPECT_FALSE(loadImage(path, ColorSpace::Srgb).has_value());
			Logger::getInstance().flush();
			ASSERT_EQ(errors.size(), 1u);
			const std::u8string name = path.filename().u8string();
			EXPECT_NE(errors[0].find(std::string(name.begin(), name.end())), std::string::npos) << errors[0];
		}

		std::filesystem::path folder;
		std::vector<std::string> errors;
	private:
		Level _previousLevel{ Level::Info };
	};
}

// --- Formats ---

TEST_F(LoadImageFile, Png) { expectSixPixels(kPngRgba, true); }
TEST_F(LoadImageFile, PngWithoutAlphaIsOpaque) { expectSixPixels(kPngRgb, false); }
TEST_F(LoadImageFile, PngWithAPalette) { expectSixPixels(kPngPalette, false); }
TEST_F(LoadImageFile, Tga) { expectSixPixels(kTga, true); }
TEST_F(LoadImageFile, CompressedTga) { expectSixPixels(kTgaRle, true); }
TEST_F(LoadImageFile, Bmp) { expectSixPixels(kBmp, false); }

TEST_F(LoadImageFile, Jpeg)
{
	const std::optional<Image> image = loadImage(write("image.jpg", kJpeg), ColorSpace::Srgb);
	ASSERT_TRUE(image.has_value());
	EXPECT_EQ(image->width, 16u);
	EXPECT_EQ(image->height, 8u);
	// JPEG loses a little.
	const Pixel pixel = at(*image, 9, 5);
	EXPECT_NEAR(pixel[0], 200, 3);
	EXPECT_NEAR(pixel[1], 100, 3);
	EXPECT_NEAR(pixel[2], 50, 3);
	EXPECT_EQ(pixel[3], 255);
}

TEST_F(LoadImageFile, GreysBecomeColors)
{
	const std::optional<Image> image = loadImage(write("grey.png", kPngGrey), ColorSpace::Srgb);
	ASSERT_TRUE(image.has_value());
	EXPECT_EQ(at(*image, 0, 0), (Pixel{ 0, 0, 0, 255 }));
	EXPECT_EQ(at(*image, 1, 0), (Pixel{ 200, 200, 200, 255 }));
}

TEST_F(LoadImageFile, SixteenBitsBecomeEight)
{
	const std::optional<Image> image = loadImage(write("deep.png", kPng16), ColorSpace::Linear);
	ASSERT_TRUE(image.has_value());
	EXPECT_EQ(at(*image, 0, 0), (Pixel{ 255, 128, 0, 255 }));
}

TEST_F(LoadImageFile, TheColorSpaceIsTheOneGiven)
{
	const std::filesystem::path path = write("image.png", kPngRgba);
	EXPECT_EQ(loadImage(path, ColorSpace::Srgb)->colorSpace, ColorSpace::Srgb);
	EXPECT_EQ(loadImage(path, ColorSpace::Linear)->colorSpace, ColorSpace::Linear);
}

TEST_F(LoadImageFile, AnyCharacterInThePath)
{
	// Accents, and characters no single Windows code page has together.
	EXPECT_TRUE(loadImage(write(u8"été 木 ж.png", kPngRgba), ColorSpace::Srgb).has_value());
	expectRefused(folder / u8"absent é 木 ж.png");
}

TEST_F(LoadImageFile, ThenItsMipmaps)
{
	std::optional<Image> image = loadImage(write("image.png", kPngRgba), ColorSpace::Srgb);
	ASSERT_TRUE(image.has_value());
	generateMips(*image);
	EXPECT_EQ(image->levels.size(), 2u);	// 3 x 2, 1 x 1
}

// --- What is refused ---

TEST_F(LoadImageFile, AMissingFile) { expectRefused(folder / "absent.png"); }
TEST_F(LoadImageFile, AnEmptyFile) { expectRefused(write("empty.png", {})); }
TEST_F(LoadImageFile, AFolder) { expectRefused(folder); }
TEST_F(LoadImageFile, AFormatTheEngineDoesNotRead) { expectRefused(write("image.gif", kGif)); }
TEST_F(LoadImageFile, AnImageTooLarge) { expectRefused(write("huge.png", kPngHuge)); }

TEST_F(LoadImageFile, ATruncatedFile)
{
	expectRefused(write("cut.png", std::span(kPngRgba).first(kPngRgba.size() / 2)));
}

TEST_F(LoadImageFile, ATextFile)
{
	const std::string_view text = "This is not an image, whatever its name says.";
	expectRefused(write("text.png", std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size())));
}
