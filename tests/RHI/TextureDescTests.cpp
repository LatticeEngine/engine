#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/Texture.h"

// What a texture can be, the same for each backend. No GPU here.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Format;
	using lattice::rhi::isValid;
	using lattice::rhi::TextureDesc;
	using lattice::rhi::TextureLevel;
	using lattice::rhi::TextureUsage;

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& messages) : _messages(messages) {}
		void write(Level level, Category category, std::string_view message, std::string_view) override
		{
			if (category == Category::Renderer && level >= Level::Warn)
				_messages.emplace_back(message);
		}
	private:
		std::vector<std::string>& _messages;
	};

	class RhiTextureDesc : public testing::Test {
	protected:
		void SetUp() override
		{
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
		}
		void TearDown() override
		{
			EXPECT_TRUE(messages.empty()) << messages.front();
			Logger::getInstance().clearSinks();
		}

		static TextureDesc make(TextureUsage usage, Format format, std::uint32_t width = 64, std::uint32_t height = 32)
		{
			TextureDesc desc;
			desc.usage = usage;
			desc.format = format;
			desc.width = width;
			desc.height = height;
			desc.name = "Test";
			return desc;
		}
		void expectRefused(const TextureDesc& desc, std::string_view text)
		{
			Logger::getInstance().flush();	// or the same message twice is only counted
			EXPECT_FALSE(isValid(desc));
			ASSERT_EQ(messages.size(), 1u);
			EXPECT_NE(messages.front().find(text), std::string::npos) << messages.front();
			EXPECT_NE(messages.front().find("\"Test\""), std::string::npos) << messages.front();
			messages.clear();
		}

		std::vector<std::string> messages;
	};

	const std::uint32_t kPixel = 0;
	const TextureLevel kLevel{ &kPixel };
}

TEST_F(RhiTextureDesc, EachUsageHasItsFormats)
{
	EXPECT_TRUE(isValid(make(TextureUsage::DepthTarget, Format::D32Float)));
	expectRefused(make(TextureUsage::DepthTarget, Format::RGBA8Unorm), "must be D32Float");

	for (const Format format : { Format::RGBA8Unorm, Format::RGBA8UnormSrgb, Format::BGRA8UnormSrgb, Format::RGBA16Float, Format::RG16Float })
		EXPECT_TRUE(isValid(make(TextureUsage::RenderTarget, format)));
	expectRefused(make(TextureUsage::RenderTarget, Format::D32Float), "format of a render target");

	for (const Format format : { Format::RGBA8Unorm, Format::RGBA16Float, Format::R32Float, Format::R32Uint })
		EXPECT_TRUE(isValid(make(TextureUsage::Storage, format)));
	expectRefused(make(TextureUsage::Storage, Format::RGBA8UnormSrgb), "format of a storage texture");

	for (const Format format : { Format::RGBA8Unorm, Format::RGBA8UnormSrgb, Format::R8Unorm, Format::BC5Unorm, Format::BC7Unorm, Format::BC7UnormSrgb }) {
		TextureDesc desc = make(TextureUsage::Sampled, format);
		desc.levels = { &kLevel, 1 };
		EXPECT_TRUE(isValid(desc));
	}
	expectRefused(make(TextureUsage::Sampled, Format::RGBA16Float), "format of a sampled texture");
	expectRefused(make(static_cast<TextureUsage>(9), Format::RGBA8Unorm), "unknown usage 9");
}

TEST_F(RhiTextureDesc, TheSizeHasLimits)
{
	EXPECT_TRUE(isValid(make(TextureUsage::DepthTarget, Format::D32Float, 1, 16384)));
	expectRefused(make(TextureUsage::DepthTarget, Format::D32Float, 0, 1), "its size is 0x1");
	expectRefused(make(TextureUsage::DepthTarget, Format::D32Float, 1, 0), "its size is 1x0");
	expectRefused(make(TextureUsage::DepthTarget, Format::D32Float, 16385, 1), "from 1 to 16384");
}

TEST_F(RhiTextureDesc, OnlyASampledTextureHasPixels)
{
	expectRefused(make(TextureUsage::Sampled, Format::RGBA8Unorm), "it has 0 levels, 64x32 pixels take from 1 to 7");
	for (const TextureDesc& base : { make(TextureUsage::DepthTarget, Format::D32Float), make(TextureUsage::RenderTarget, Format::RGBA8Unorm), make(TextureUsage::Storage, Format::RGBA8Unorm) }) {
		TextureDesc desc = base;
		desc.levels = { &kLevel, 1 };
		expectRefused(desc, "takes no levels");
	}

	std::array<TextureLevel, 8> levels;
	levels.fill(kLevel);
	TextureDesc desc = make(TextureUsage::Sampled, Format::RGBA8Unorm);
	desc.levels = levels;
	expectRefused(desc, "it has 8 levels");
	desc.levels = std::span(levels).first(7);
	EXPECT_TRUE(isValid(desc));
	levels[3].data = nullptr;
	expectRefused(desc, "level 3 has no data");
	levels[3] = { &kPixel, 31 };	// 8 pixels of 4 bytes
	expectRefused(desc, "level 3 has a rowPitch smaller than a row");
	levels[3].rowPitch = 32;
	EXPECT_TRUE(isValid(desc));
}

TEST_F(RhiTextureDesc, ACompressedOneHasWholeBlocks)
{
	TextureLevel level = kLevel;
	TextureDesc desc = make(TextureUsage::Sampled, Format::BC7Unorm, 62, 32);
	desc.levels = { &level, 1 };
	expectRefused(desc, "a multiple of 4");
	desc.width = 64;
	level.rowPitch = 255;	// 16 blocks of 16 bytes
	expectRefused(desc, "smaller than a row");
	level.rowPitch = 256;
	EXPECT_TRUE(isValid(desc));
}

TEST_F(RhiTextureDesc, StorageLevelsAndCubes)
{
	TextureDesc desc = make(TextureUsage::Storage, Format::RGBA16Float, 64, 64);
	for (const std::uint32_t count : { 0u, 8u }) {
		desc.levelCount = count;
		expectRefused(desc, "64x64 pixels take from 1 to 7");
	}
	desc.levelCount = 7;
	desc.isCube = true;
	EXPECT_TRUE(isValid(desc));
	desc.height = 32;
	expectRefused(desc, "square faces");
	desc = make(TextureUsage::RenderTarget, Format::RGBA16Float, 64, 64);
	desc.isCube = true;
	expectRefused(desc, "a cube must be a storage texture");
}
