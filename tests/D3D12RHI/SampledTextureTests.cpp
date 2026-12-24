#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Readback.h"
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
