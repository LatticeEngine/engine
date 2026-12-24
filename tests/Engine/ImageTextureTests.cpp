#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "D3D12/Device.h"
#include "Engine/ImageTexture.h"
#include "Image/Image.h"
#include "Logging/Logger.h"
#include "RHI/CommandList.h"
#include "RHI/Format.h"
#include "RHI/Readback.h"

// ADR-0020, section 6: engine::createTexture, from an image to a texture. These tests need a GPU that
// runs Direct3D 12; on a machine without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::image::ColorSpace;
	using lattice::image::Image;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::TextureHandle;

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category, std::string_view msg, std::string_view) override
		{
			if (level >= Level::Error)
				_errors.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
	};

	class D3D12ImageTexture : public ::testing::Test {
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
		}

		void TearDown() override
		{
			list.reset();
			device.reset();
			Logger& logger = Logger::getInstance();
			logger.flush();
			for (const std::string& error : errors)
				ADD_FAILURE() << error;
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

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

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
	private:
		Level _previousLevel{ Level::Info };
	};
}

TEST_F(D3D12ImageTexture, HoldsEveryLevelOfTheImage)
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

TEST_F(D3D12ImageTexture, TheColorSpacePicksTheFormat)
{
	const TextureHandle color = lattice::engine::createTexture(*device, image(4, 4, ColorSpace::Srgb));
	const TextureHandle data = lattice::engine::createTexture(*device, image(4, 4, ColorSpace::Linear));
	EXPECT_EQ(device->texture(color)->format, Format::RGBA8UnormSrgb);
	EXPECT_EQ(device->texture(data)->format, Format::RGBA8Unorm);
}

TEST_F(D3D12ImageTexture, AnEmptyImageIsRefused)
{
	EXPECT_TRUE(lattice::engine::createTexture(*device, Image{}, "Empty image").isNull());
	Logger::getInstance().flush();
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Empty image"), std::string::npos) << errors[0];
	errors.clear();
}
