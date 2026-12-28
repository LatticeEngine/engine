#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <d3d12sdklayers.h>

#include "AssetTool/ImageCompression.h"
#include "D3D12/Device.h"
#include "Image/Image.h"
#include "Logging/Logger.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"

// ADR-0020, step 4: textures read by shaders.
//
//   desc.usage = TextureUsage::Sampled
//   desc.levels = { { full image }, { half }, { quarter }... }
//   device.createTexture(desc)
//
// The pixels are checked by reading them back. These tests need a GPU that runs Direct3D 12; on a
// machine without one (CI), they are skipped, except the first ones.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Format;
	using lattice::rhi::maxTextureLevels;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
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

	// An image whose bytes tell the column, the row and the level: a pixel out of place shows.
	std::vector<std::byte> image(std::uint32_t width, std::uint32_t height, std::uint32_t level = 0)
	{
		std::vector<std::byte> pixels;
		pixels.reserve(static_cast<std::size_t>(width) * height * 4);
		for (std::uint32_t y = 0; y < height; ++y)
			for (std::uint32_t x = 0; x < width; ++x) {
				pixels.push_back(static_cast<std::byte>(x & 0xFF));
				pixels.push_back(static_cast<std::byte>(y & 0xFF));
				pixels.push_back(static_cast<std::byte>(((x >> 8) ^ (y >> 8)) & 0xFF));
				pixels.push_back(static_cast<std::byte>(200 + level));
			}
		return pixels;
	}

	// The images of the first count levels of a texture, each half the one before.
	std::vector<std::vector<std::byte>> chain(std::uint32_t width, std::uint32_t height, std::uint32_t count)
	{
		std::vector<std::vector<std::byte>> images;
		for (std::uint32_t level = 0; level < count; ++level)
			images.push_back(image(std::max(1u, width >> level), std::max(1u, height >> level), level));
		return images;
	}
	std::vector<TextureLevel> levelsOf(const std::vector<std::vector<std::byte>>& images)
	{
		std::vector<TextureLevel> levels;
		for (const std::vector<std::byte>& pixels : images)
			levels.push_back({ pixels.data() });
		return levels;
	}

	class D3D12SampledTexture : public ::testing::Test {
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

		TextureDesc sampledDesc(std::uint32_t width, std::uint32_t height, const std::vector<TextureLevel>& levels) const
		{
			TextureDesc desc;
			desc.usage = TextureUsage::Sampled;
			desc.format = Format::RGBA8Unorm;
			desc.width = width;
			desc.height = height;
			desc.levels = levels;
			desc.name = "Test image";
			return desc;
		}

		// One level of a texture, read back.
		std::optional<ReadbackData> read(TextureHandle texture, std::uint32_t level = 0)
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

		// Creates a texture of count levels and checks the size and the bytes of each.
		void expectRoundTrip(std::uint32_t width, std::uint32_t height, std::uint32_t count)
		{
			SCOPED_TRACE(std::to_string(width) + "x" + std::to_string(height) + ", " + std::to_string(count) + " levels");
			const std::vector<std::vector<std::byte>> images = chain(width, height, count);
			const std::vector<TextureLevel> levels = levelsOf(images);
			const TextureHandle texture = device->createTexture(sampledDesc(width, height, levels));
			ASSERT_FALSE(texture.isNull());
			for (std::uint32_t level = 0; level < count; ++level) {
				const std::optional<ReadbackData> data = read(texture, level);
				ASSERT_TRUE(data.has_value()) << level;
				EXPECT_EQ(data->width, std::max(1u, width >> level)) << level;
				EXPECT_EQ(data->height, std::max(1u, height >> level)) << level;
				EXPECT_TRUE(data->pixels == images[level]) << level;
			}
			device->destroy(texture);
		}

		// The texture is refused, with one error that says why.
		void expectRefused(const TextureDesc& desc, std::string_view reason)
		{
			EXPECT_TRUE(device->createTexture(desc).isNull());
			Logger::getInstance().flush();
			ASSERT_EQ(errors.size(), 1u);
			EXPECT_NE(errors[0].find(reason), std::string::npos) << errors[0];
			EXPECT_NE(errors[0].find("Test image"), std::string::npos) << errors[0];
			errors.clear();
		}

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel = Level::Info;
	};
}

// No GPU needed.
TEST(TextureLevels, GoDownToOnePixel)
{
	static_assert(maxTextureLevels(1, 1) == 1);
	static_assert(maxTextureLevels(2, 2) == 2);
	static_assert(maxTextureLevels(3, 3) == 2);
	static_assert(maxTextureLevels(256, 256) == 9);
	static_assert(maxTextureLevels(256, 1) == 9);	// the larger side counts
	static_assert(maxTextureLevels(1, 300) == 9);
	static_assert(maxTextureLevels(16384, 16384) == 15);
	SUCCEED();
}

TEST_F(D3D12SampledTexture, OneLevelIsEnough)
{
	expectRoundTrip(64, 64, 1);		// rows of 256 bytes: no padding
	expectRoundTrip(100, 60, 1);	// padded rows
}

TEST_F(D3D12SampledTexture, KeepsEveryLevel)
{
	expectRoundTrip(64, 64, 7);
	expectRoundTrip(300, 200, 9);
}

TEST_F(D3D12SampledTexture, TheChainCanStopEarly)
{
	expectRoundTrip(256, 128, 3);
}

TEST_F(D3D12SampledTexture, UnusualSizes)
{
	expectRoundTrip(1, 1, 1);
	expectRoundTrip(1, 37, 6);
	expectRoundTrip(255, 3, 8);
}

TEST_F(D3D12SampledTexture, ALargeImage)
{
	expectRoundTrip(2048, 1024, 12);
}

TEST_F(D3D12SampledTexture, KeepsSrgbBytesAsTheyAre)
{
	const std::vector<std::vector<std::byte>> images = chain(32, 32, 1);
	const std::vector<TextureLevel> levels = levelsOf(images);
	TextureDesc desc = sampledDesc(32, 32, levels);
	desc.format = Format::RGBA8UnormSrgb;
	const std::optional<ReadbackData> data = read(device->createTexture(desc));
	ASSERT_TRUE(data.has_value());
	EXPECT_EQ(data->format, Format::RGBA8UnormSrgb);
	EXPECT_TRUE(data->pixels == images[0]);
}

TEST_F(D3D12SampledTexture, SkipsTheEndOfTheRowsWithARowPitch)
{
	// A 10 x 8 image inside one of 16 x 8: rows of 40 bytes, 64 apart.
	const std::vector<std::byte> large = image(16, 8);
	const std::vector<TextureLevel> levels{ { large.data(), 64 } };
	const std::optional<ReadbackData> data = read(device->createTexture(sampledDesc(10, 8, levels)));
	ASSERT_TRUE(data.has_value());
	EXPECT_TRUE(data->pixels == image(10, 8));
}

TEST_F(D3D12SampledTexture, TheDataCanBeReusedRightAfterTheCall)
{
	std::vector<std::byte> pixels = image(20, 20);
	const std::vector<TextureLevel> levels{ { pixels.data() } };
	const TextureHandle texture = device->createTexture(sampledDesc(20, 20, levels));
	std::fill(pixels.begin(), pixels.end(), std::byte{ 0 });
	const std::optional<ReadbackData> data = read(texture);
	ASSERT_TRUE(data.has_value());
	EXPECT_TRUE(data->pixels == image(20, 20));
}

TEST_F(D3D12SampledTexture, CanBeReadBackSeveralTimes)
{
	// The copy must leave it in the state it found it.
	const std::vector<std::vector<std::byte>> images = chain(32, 32, 2);
	const std::vector<TextureLevel> levels = levelsOf(images);
	const TextureHandle texture = device->createTexture(sampledDesc(32, 32, levels));
	for (int i = 0; i < 3; ++i) {
		const std::optional<ReadbackData> data = read(texture, 1);
		ASSERT_TRUE(data.has_value());
		EXPECT_TRUE(data->pixels == images[1]);
	}
}

TEST_F(D3D12SampledTexture, CanBeDestroyedBeforeItsCopyIsSent)
{
	const std::vector<std::byte> pixels = image(20, 20);
	const std::vector<TextureLevel> levels{ { pixels.data() } };
	const TextureHandle texture = device->createTexture(sampledDesc(20, 20, levels));
	device->destroy(texture);
	device->waitIdle();
	EXPECT_EQ(device->texture(texture), nullptr);
}

TEST_F(D3D12SampledTexture, TakesNoDepthView)
{
	const std::vector<std::byte> pixels = image(4, 4);
	const std::vector<TextureLevel> levels{ { pixels.data() } };
	for (std::uint32_t i = 0; i < lattice::d3d12::Device::kMaxDepthTargets + 1; ++i)
		ASSERT_FALSE(device->createTexture(sampledDesc(4, 4, levels)).isNull()) << i;
}

TEST_F(D3D12SampledTexture, RefusesAWrongNumberOfLevels)
{
	expectRefused(sampledDesc(4, 4, {}), "levels");
	const std::vector<std::byte> pixels = image(4, 4);
	const std::vector<TextureLevel> tooMany(4, TextureLevel{ pixels.data() });	// 4x4, 2x2, 1x1: 3 at most
	expectRefused(sampledDesc(4, 4, tooMany), "from 1 to 3");
}

TEST_F(D3D12SampledTexture, RefusesALevelWithoutData)
{
	const std::vector<std::byte> pixels = image(4, 4);
	const std::vector<TextureLevel> levels{ { pixels.data() }, { nullptr } };
	expectRefused(sampledDesc(4, 4, levels), "level 1 has no data");
}

TEST_F(D3D12SampledTexture, RefusesARowPitchSmallerThanARow)
{
	const std::vector<std::byte> pixels = image(4, 4);
	const std::vector<TextureLevel> levels{ { pixels.data(), 15 } };
	expectRefused(sampledDesc(4, 4, levels), "rowPitch");
}

TEST_F(D3D12SampledTexture, RefusesAFormatOrASizeThatCannotBeRead)
{
	const std::vector<std::byte> pixels = image(4, 4);
	const std::vector<TextureLevel> levels{ { pixels.data() } };
	TextureDesc desc = sampledDesc(4, 4, levels);
	desc.format = Format::D32Float;
	expectRefused(desc, "format");
	expectRefused(sampledDesc(0, 4, levels), "size");
	expectRefused(sampledDesc(4, lattice::rhi::kMaxTextureSize + 1, levels), "size");
}

TEST_F(D3D12SampledTexture, ADepthTargetTakesNoLevels)
{
	const std::vector<std::byte> pixels = image(4, 4);
	const std::vector<TextureLevel> levels{ { pixels.data() } };
	TextureDesc desc = sampledDesc(4, 4, levels);
	desc.usage = TextureUsage::DepthTarget;
	desc.format = Format::D32Float;
	expectRefused(desc, "levels");
}

// --- Compressed formats (ADR-0026, step 1) ---
//
// The blocks are written by hand, then a compute shader reads their pixels.

namespace {
	using lattice::rhi::ResourceState;

	using Block = std::array<std::uint8_t, 16>;	// 4 x 4 pixels
	using Pixel = std::array<std::uint8_t, 4>;

	// Writes the low bits of value from the position at, and moves it.
	void put(Block& block, std::uint32_t& at, std::uint32_t value, std::uint32_t bits)
	{
		for (std::uint32_t i = 0; i < bits; ++i, ++at)
			block[at / 8] |= static_cast<std::uint8_t>((value >> i & 1) << at % 8);
	}

	// Red is left in the even columns and right in the others; green is top in the even rows and bottom in the
	// others. Each channel has 2 values of 8 bits, then 3 bits per pixel: 0 is the first value, 1 the second.
	Block bc5(std::uint8_t left, std::uint8_t right, std::uint8_t top, std::uint8_t bottom)
	{
		Block block{};
		std::uint32_t at = 0;
		put(block, at, left, 8);
		put(block, at, right, 8);
		for (std::uint32_t i = 0; i < 16; ++i)
			put(block, at, i % 2, 3);
		put(block, at, top, 8);
		put(block, at, bottom, 8);
		for (std::uint32_t i = 0; i < 16; ++i)
			put(block, at, i / 4 % 2, 3);
		return block;
	}

	// The colour a in the even columns, b in the others, the alpha of a everywhere. In the mode 5 of BC7: 2 colours
	// of 7 bits per channel, the 8th bit is the first one again; 2 alphas of 8 bits; 2 bits per pixel for the colour,
	// then for the alpha, but only 1 for the first pixel.
	Block bc7(const Pixel& a, const Pixel& b)
	{
		Block block{};
		std::uint32_t at = 0;
		put(block, at, 1 << 5, 6);	// the mode
		put(block, at, 0, 2);		// no channels swapped
		for (std::size_t channel = 0; channel < 3; ++channel) {
			put(block, at, a[channel] >> 1, 7);
			put(block, at, b[channel] >> 1, 7);
		}
		put(block, at, a[3], 8);
		put(block, at, a[3], 8);
		for (std::uint32_t i = 0; i < 16; ++i)
			put(block, at, i % 2 * 3, i == 0 ? 1 : 2);
		return block;	// the alpha indices stay 0
	}

	class D3D12CompressedTexture : public D3D12SampledTexture {
	protected:
		TextureDesc compressedDesc(Format format, std::uint32_t width, std::uint32_t height, const std::vector<TextureLevel>& levels) const
		{
			TextureDesc desc = sampledDesc(width, height, levels);
			desc.format = format;
			return desc;
		}

		// The pixels of a level as a shader reads them, from 0 to 255.
		std::vector<Pixel> decode(TextureHandle texture, std::uint32_t width, std::uint32_t height, std::uint32_t level = 0)
		{
			if (_copyLevel.isNull()) {
				const auto shader = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, "CopyLevel", lattice::rhi::ShaderStage::Compute);
				if (!shader)
					return {};
				lattice::rhi::ComputePipelineDesc pipeline;
				pipeline.computeShader = &*shader;
				_copyLevel = device->createComputePipeline(pipeline);
			}
			TextureDesc desc;
			desc.usage = TextureUsage::Storage;
			desc.format = Format::RGBA8Unorm;
			desc.width = width;
			desc.height = height;
			const TextureHandle copy = device->createTexture(desc);

			device->beginFrame();
			list->begin();
			list->barrier(copy, ResourceState::ShaderRead, ResourceState::ShaderWrite);
			list->setComputePipeline(_copyLevel);
			list->setConstants(0, std::array<std::uint32_t, 4>{ level });
			list->setTexture(0, texture);
			list->setStorageTexture(0, copy);
			list->dispatch(width, height);
			list->barrier(copy, ResourceState::ShaderWrite, ResourceState::CopySource);
			const ReadbackHandle readback = list->readTexture(copy);
			list->end();
			device->submit(*list);
			device->endFrame();
			device->waitIdle();
			device->destroy(copy);
			const std::optional<ReadbackData> data = device->takeReadback(readback);
			if (!data)
				return {};
			std::vector<Pixel> pixels(data->pixels.size() / 4);
			std::memcpy(pixels.data(), data->pixels.data(), data->pixels.size());
			return pixels;
		}
	private:
		lattice::rhi::ComputePipelineHandle _copyLevel;
	};
}

TEST_F(D3D12CompressedTexture, Bc5HasTwoChannels)
{
	const Block block = bc5(200, 100, 30, 220);
	const std::vector<TextureLevel> levels{ { block.data() } };
	const std::vector<Pixel> pixels = decode(device->createTexture(compressedDesc(Format::BC5Unorm, 4, 4, levels)), 4, 4);
	ASSERT_EQ(pixels.size(), 16u);
	for (std::uint32_t i = 0; i < 16; ++i)
		EXPECT_EQ(pixels[i], (Pixel{ static_cast<std::uint8_t>(i % 2 == 0 ? 200 : 100), static_cast<std::uint8_t>(i / 4 % 2 == 0 ? 30 : 220), 0, 255 })) << i;
}

TEST_F(D3D12CompressedTexture, Bc7HasFourChannels)
{
	const Pixel a{ 255, 0, 255, 77 };
	const Pixel b{ 0, 255, 0, 77 };
	const Block block = bc7(a, b);
	const std::vector<TextureLevel> levels{ { block.data() } };
	const std::vector<Pixel> pixels = decode(device->createTexture(compressedDesc(Format::BC7Unorm, 4, 4, levels)), 4, 4);
	ASSERT_EQ(pixels.size(), 16u);
	for (std::uint32_t i = 0; i < 16; ++i)
		EXPECT_EQ(pixels[i], i % 2 == 0 ? a : b) << i;
}

TEST_F(D3D12CompressedTexture, TheSrgbFormatGivesLinearColours)
{
	// 189 out of 255 in sRGB is 0.509 in linear: 130. Alpha is not converted.
	const Pixel grey{ 189, 189, 189, 189 };
	const Block block = bc7(grey, grey);
	const std::vector<TextureLevel> levels{ { block.data() } };
	const std::vector<Pixel> linear = decode(device->createTexture(compressedDesc(Format::BC7Unorm, 4, 4, levels)), 4, 4);
	const std::vector<Pixel> srgb = decode(device->createTexture(compressedDesc(Format::BC7UnormSrgb, 4, 4, levels)), 4, 4);
	ASSERT_EQ(linear.size(), 16u);
	ASSERT_EQ(srgb.size(), 16u);
	EXPECT_EQ(linear[0], grey);
	EXPECT_NEAR(srgb[0][0], 130, 1);
	EXPECT_EQ(srgb[0][3], 189);
}

TEST_F(D3D12CompressedTexture, EachBlockIsAtItsPlace)
{
	// 12 x 8 pixels: 2 rows of 3 blocks. Then the same with 16 bytes to skip after each row.
	std::vector<Block> tight;
	std::vector<Block> spaced;
	for (std::uint8_t row = 0; row < 2; ++row) {
		for (std::uint8_t column = 0; column < 3; ++column) {
			const auto red = static_cast<std::uint8_t>(10 + column);
			const auto green = static_cast<std::uint8_t>(20 + row);
			tight.push_back(bc5(red, red, green, green));
			spaced.push_back(tight.back());
		}
		spaced.push_back(bc5(255, 255, 255, 255));
	}
	for (const TextureLevel& level : { TextureLevel{ tight.data() }, TextureLevel{ spaced.data(), 64 } }) {
		const std::vector<TextureLevel> levels{ level };
		const std::vector<Pixel> pixels = decode(device->createTexture(compressedDesc(Format::BC5Unorm, 12, 8, levels)), 12, 8);
		ASSERT_EQ(pixels.size(), 96u);
		for (std::uint32_t i = 0; i < 96; ++i) {
			EXPECT_EQ(pixels[i][0], 10 + i % 12 / 4) << "pitch " << level.rowPitch << ", pixel " << i;
			EXPECT_EQ(pixels[i][1], 20 + i / 12 / 4) << "pitch " << level.rowPitch << ", pixel " << i;
		}
	}
}

TEST_F(D3D12CompressedTexture, ALevelSmallerThanABlockTakesAWholeOne)
{
	// 12 x 4, 6 x 2, 3 x 1, 1 x 1: 3, 2, 1 and 1 blocks.
	const std::array<std::uint32_t, 4> counts{ 3, 2, 1, 1 };
	std::vector<std::vector<Block>> blocks;
	std::vector<TextureLevel> levels;
	for (std::uint32_t level = 0; level < 4; ++level) {
		const auto value = static_cast<std::uint8_t>(50 * (level + 1));
		blocks.emplace_back(counts[level], bc5(value, value, value, value));
	}
	for (std::uint32_t level = 0; level < 4; ++level)
		levels.push_back({ blocks[level].data(), counts[level] * 16 });	// the smallest rowPitch allowed
	const TextureHandle texture = device->createTexture(compressedDesc(Format::BC5Unorm, 12, 4, levels));
	ASSERT_FALSE(texture.isNull());
	for (std::uint32_t level = 0; level < 4; ++level) {
		const std::vector<Pixel> pixels = decode(texture, std::max(1u, 12u >> level), std::max(1u, 4u >> level), level);
		ASSERT_FALSE(pixels.empty());
		for (const Pixel& pixel : pixels)
			EXPECT_EQ(pixel[0], 50 * (level + 1)) << level;
	}
}

TEST_F(D3D12CompressedTexture, RefusesASizeThatIsNotAMultipleOfFour)
{
	const std::vector<Block> blocks(4);
	const std::vector<TextureLevel> levels{ { blocks.data() } };
	expectRefused(compressedDesc(Format::BC7Unorm, 6, 4, levels), "multiple of 4");
	expectRefused(compressedDesc(Format::BC7Unorm, 4, 6, levels), "multiple of 4");
	expectRefused(compressedDesc(Format::BC5Unorm, 1, 1, levels), "multiple of 4");
}

TEST_F(D3D12CompressedTexture, RefusesARowPitchSmallerThanARowOfBlocks)
{
	const std::vector<Block> blocks(4);
	expectRefused(compressedDesc(Format::BC7Unorm, 8, 4, { { blocks.data(), 31 } }), "level 0 has a rowPitch");
	// 8 x 4, 4 x 2, 2 x 1: the last one is less than a block.
	const std::vector<TextureLevel> levels{ { blocks.data() }, { blocks.data() }, { blocks.data(), 15 } };
	expectRefused(compressedDesc(Format::BC7Unorm, 8, 4, levels), "level 2 has a rowPitch");
}

TEST_F(D3D12CompressedTexture, OnlySampledTexturesCanBeCompressed)
{
	for (const TextureUsage usage : { TextureUsage::DepthTarget, TextureUsage::RenderTarget, TextureUsage::Storage }) {
		TextureDesc desc = compressedDesc(Format::BC7Unorm, 4, 4, {});
		desc.usage = usage;
		expectRefused(desc, "format");
	}
}

TEST_F(D3D12CompressedTexture, CannotBeReadBack)
{
	const Block block = bc5(1, 2, 3, 4);
	const std::vector<TextureLevel> levels{ { block.data() } };
	EXPECT_FALSE(read(device->createTexture(compressedDesc(Format::BC5Unorm, 4, 4, levels))).has_value());
	Logger::getInstance().flush();
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("format"), std::string::npos) << errors[0];
	errors.clear();
}

// --- The compression of lattice_asset_tool (ADR-0026, step 6) ---

namespace {
	using lattice::asset::MotifTexture;
	using lattice::assettool::ImageContent;
	using lattice::image::ColorSpace;
	using lattice::image::Image;

	// Slopes, sharp edges and grain, as in a photograph.
	Image picture(std::uint32_t size, ColorSpace colorSpace, bool hasAlpha)
	{
		Image image{ size, size, colorSpace, {} };
		std::vector<std::byte>& pixels = image.levels.emplace_back();
		std::uint32_t random = 1;
		for (std::uint32_t y = 0; y < size; ++y)
			for (std::uint32_t x = 0; x < size; ++x) {
				random = random * 1664525 + 1013904223;
				const float grain = static_cast<float>(random >> 28) - 7.5f;
				const float u = static_cast<float>(x) / 32.0f;
				const float v = static_cast<float>(y) / 32.0f;
				const float edge = (x / 13 + y / 17) % 2 == 0 ? 40.0f : -40.0f;
				const std::array<float, 4> channels{ 128.0f + 60.0f * std::sin(u) + edge + grain, 110.0f + 50.0f * std::sin(v + u) + edge + grain,
					90.0f + 40.0f * std::cos(v) + edge * 0.5f + grain, hasAlpha ? 128.0f + 120.0f * std::sin(u * 2.0f) : 255.0f };
				for (const float channel : channels)
					pixels.push_back(static_cast<std::byte>(std::clamp(channel, 0.0f, 255.0f)));
			}
		return image;
	}

	// The average error of the channels from 0 to count - 1: the root of the mean of the squares, out of 255.
	double errorOf(const std::vector<std::byte>& expected, const std::vector<Pixel>& actual, std::size_t count)
	{
		double sum = 0.0;
		for (std::size_t i = 0; i < actual.size(); ++i)
			for (std::size_t channel = 0; channel < count; ++channel)
				sum += std::pow(std::to_integer<int>(expected[i * 4 + channel]) - actual[i][channel], 2.0);
		return std::sqrt(sum / static_cast<double>(actual.size() * count));
	}
}

TEST_F(D3D12CompressedTexture, TheImagesOfTheToolStayCloseToTheOriginal)
{
	struct Case {
		const char* name;
		ColorSpace colorSpace;
		ImageContent content;
		bool hasAlpha;
		std::size_t channels;
		double limit;	// of level 0
	};
	for (const Case& test : { Case{ "colour", ColorSpace::Srgb, ImageContent::Values, false, 4, 1.5 }, Case{ "colour and alpha", ColorSpace::Srgb, ImageContent::Values, true, 4, 3.0 },
			Case{ "data", ColorSpace::Linear, ImageContent::Values, false, 4, 1.5 }, Case{ "normals", ColorSpace::Linear, ImageContent::Normals, false, 2, 2.5 } }) {
		const Image source = lattice::assettool::prepareImage(picture(64, test.colorSpace, test.hasAlpha), { .content = test.content });
		const MotifTexture compressed = lattice::assettool::compressImage(source, test.content);
		std::vector<TextureLevel> levels;
		for (const std::vector<std::byte>& level : compressed.levels)
			levels.push_back({ level.data() });
		// Not as sRGB: the shader would give linear values.
		const Format format = compressed.format == Format::BC7UnormSrgb ? Format::BC7Unorm : compressed.format;
		const TextureHandle texture = device->createTexture(compressedDesc(format, 64, 64, levels));
		for (std::uint32_t level = 0; level < levels.size(); ++level) {
			const std::vector<Pixel> pixels = decode(texture, source.levelWidth(level), source.levelHeight(level), level);
			ASSERT_EQ(pixels.size() * 4, source.levels[level].size());
			// Each level has the same shapes in half as many pixels: a block has twice as much to hold.
			const double limit = std::min(test.limit * std::exp2(level), 20.0);
			EXPECT_LT(errorOf(source.levels[level], pixels, test.channels), limit) << test.name << ", level " << level;
		}
	}
}
