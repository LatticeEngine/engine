#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/CommandList.h"
#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Platform/Window.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Readback.h"
#include "RHI/SwapChain.h"
#include "RHI/Texture.h"

// ADR-0020, step 1: reading pixels back.
//
//   ReadbackHandle readback = list.readTexture(backBuffer)     in the CopySource state
//   device.takeReadback(readback)                              nothing until the GPU has copied
//
// These tests need a GPU that runs Direct3D 12; on a machine without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Vec4;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::TextureDesc;
	using lattice::rhi::TextureHandle;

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

	using Pixel = std::array<int, 4>;	// red, green, blue, alpha, from 0 to 255

	// Colours made of 0 and 1 only: the same bytes whether they are converted to sRGB or not.
	const Vec4 kRed{ 1.0f, 0.0f, 0.0f, 1.0f };
	const Vec4 kCyan{ 0.0f, 1.0f, 1.0f, 1.0f };
	constexpr Pixel kRedPixel{ 255, 0, 0, 255 };
	constexpr Pixel kCyanPixel{ 0, 255, 255, 255 };

	Pixel pixelAt(const ReadbackData& data, std::uint32_t x, std::uint32_t y)
	{
		const std::size_t start = (static_cast<std::size_t>(y) * data.width + x) * 4;
		Pixel pixel{};
		for (std::size_t i = 0; i < 4; ++i)
			pixel[i] = std::to_integer<int>(data.pixels.at(start + i));
		return pixel;
	}

	class D3D12Readback : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));

			// 300 pixels are 1200 bytes, not a multiple of 256: the rows are padded in the GPU's copy.
			lattice::platform::WindowDesc desc;
			desc.title = "Lattice test";
			desc.width = 300;
			desc.height = 200;
			desc.visible = false;
			window = lattice::platform::Window::create(desc);
			ASSERT_NE(window, nullptr);

			device = lattice::d3d12::Device::create();
			if (device == nullptr)
				GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
			swapChain = device->createSwapChain(*window);
			ASSERT_NE(swapChain, nullptr);
			ASSERT_NE(swapChain->width() * 4 % 256, 0u) << "the rows must be padded for these tests";
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);
		}

		void TearDown() override
		{
			if (device != nullptr)
				device->waitIdle();
			list.reset();
			swapChain.reset();
			device.reset();

			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		// Records a frame up to its submission: clear to color, whatever draw() adds, the copy.
		template<typename Draw>
		ReadbackHandle record(const Vec4& color, Draw draw)
		{
			device->beginFrame();
			list->begin();
			const TextureHandle backBuffer = swapChain->currentBackBuffer();
			list->barrier(backBuffer, ResourceState::Present, ResourceState::RenderTarget);
			list->clearRenderTarget(backBuffer, color);
			draw(backBuffer);
			list->barrier(backBuffer, ResourceState::RenderTarget, ResourceState::CopySource);
			const ReadbackHandle readback = list->readTexture(backBuffer);
			list->barrier(backBuffer, ResourceState::CopySource, ResourceState::RenderTarget);
			list->barrier(backBuffer, ResourceState::RenderTarget, ResourceState::Present);
			list->end();
			return readback;
		}
		ReadbackHandle record(const Vec4& color)
		{
			return record(color, [](TextureHandle) {});
		}

		void finishFrame()
		{
			device->submit(*list);
			swapChain->present();
			device->endFrame();
		}

		// Runs a refused readTexture inside a valid frame, and returns its handle.
		template<typename Read>
		ReadbackHandle refused(Read read)
		{
			ReadbackHandle result;
			record(kRed, [&](TextureHandle backBuffer) { result = read(backBuffer); });
			finishFrame();
			return result;
		}

		// The one error logged since the last call; empty, and a failure, if there is not exactly one.
		std::string takeError()
		{
			Logger::getInstance().flush();
			EXPECT_EQ(errors.size(), 1u);
			const std::string error = errors.empty() ? std::string() : errors.front();
			errors.clear();
			return error;
		}
		void expectNoError()
		{
			Logger::getInstance().flush();
			for (const std::string& error : errors)
				ADD_FAILURE() << error;
		}

		std::vector<std::string> errors;
		std::unique_ptr<lattice::platform::Window> window;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::SwapChain> swapChain;
		std::unique_ptr<lattice::rhi::CommandList> list;
	private:
		Level _previousLevel = Level::Info;
	};
}

TEST_F(D3D12Readback, GivesThePixelsOfTheBackBuffer)
{
	const ReadbackHandle readback = record(kCyan);
	ASSERT_FALSE(readback.isNull());
	finishFrame();
	device->waitIdle();

	const std::optional<ReadbackData> data = device->takeReadback(readback);
	ASSERT_TRUE(data.has_value());
	EXPECT_EQ(data->format, swapChain->format());
	EXPECT_EQ(data->width, swapChain->width());
	EXPECT_EQ(data->height, swapChain->height());
	ASSERT_EQ(data->pixels.size(), static_cast<std::size_t>(data->width) * data->height * 4);
	std::size_t wrong = 0;
	for (std::uint32_t y = 0; y < data->height; ++y)
		for (std::uint32_t x = 0; x < data->width; ++x)
			wrong += pixelAt(*data, x, y) != kCyanPixel;
	EXPECT_EQ(wrong, 0u);
	expectNoError();
}

TEST_F(D3D12Readback, RowsGoFromTopToBottomWithoutPadding)
{
	// A red rectangle, x from 10 to 29 and y from 20 to 24, on cyan.
	const ReadbackHandle readback = record(kCyan, [&](TextureHandle backBuffer) {
		const float red[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
		const D3D12_RECT rect{ 10, 20, 30, 25 };
		static_cast<lattice::d3d12::CommandList&>(*list).native().ClearRenderTargetView(device->texture(backBuffer)->rtv, red, 1, &rect);
	});
	finishFrame();
	device->waitIdle();

	const std::optional<ReadbackData> data = device->takeReadback(readback);
	ASSERT_TRUE(data.has_value());
	std::size_t wrong = 0;
	for (std::uint32_t y = 0; y < data->height; ++y)
		for (std::uint32_t x = 0; x < data->width; ++x) {
			const bool inside = x >= 10 && x < 30 && y >= 20 && y < 25;
			wrong += pixelAt(*data, x, y) != (inside ? kRedPixel : kCyanPixel);
		}
	EXPECT_EQ(wrong, 0u);
}

// ADR-0020, step 2: colours are linear for the engine, sRGB in the back buffer.
TEST_F(D3D12Readback, ALinearColourIsStoredAsSrgb)
{
	EXPECT_EQ(swapChain->format(), Format::RGBA8UnormSrgb);

	const Vec4 linear{ 0.2f, 0.5f, 0.002f, 0.5f };
	const ReadbackHandle readback = record(linear);
	finishFrame();
	device->waitIdle();
	const std::optional<ReadbackData> data = device->takeReadback(readback);
	ASSERT_TRUE(data.has_value());
	EXPECT_EQ(data->format, Format::RGBA8UnormSrgb);

	const Vec4 srgb = lattice::math::linearToSrgb(linear);
	const Pixel pixel = pixelAt(*data, 0, 0);
	// D3D12 allows a small error in the conversion: 1 more or less on 255.
	EXPECT_NEAR(pixel[0], std::lround(srgb.x * 255.0f), 1);	// 124, not 51
	EXPECT_NEAR(pixel[1], std::lround(srgb.y * 255.0f), 1);	// 188, not 128
	EXPECT_NEAR(pixel[2], std::lround(srgb.z * 255.0f), 1);	// 7, not 1
	EXPECT_NEAR(pixel[3], 128, 1);							// the alpha is not converted
}

TEST_F(D3D12Readback, TheBackBufferStaysSrgbAfterAResize)
{
	device->waitIdle();
	swapChain->resize(260, 120);
	ASSERT_EQ(swapChain->width(), 260u);
	EXPECT_EQ(swapChain->format(), Format::RGBA8UnormSrgb);

	const ReadbackHandle readback = record(Vec4{ 0.2f, 0.2f, 0.2f, 1.0f });
	finishFrame();
	device->waitIdle();
	const std::optional<ReadbackData> data = device->takeReadback(readback);
	ASSERT_TRUE(data.has_value());
	EXPECT_EQ(data->width, 260u);
	EXPECT_EQ(data->height, 120u);
	EXPECT_NEAR(pixelAt(*data, 259, 119)[0], 124, 1);
	expectNoError();
}

TEST_F(D3D12Readback, GivesNothingBeforeTheListIsSubmitted)
{
	const ReadbackHandle readback = record(kRed);
	EXPECT_FALSE(device->takeReadback(readback).has_value());
	// The GPU finishes everything it has, and this list is not part of it.
	device->waitIdle();
	EXPECT_FALSE(device->takeReadback(readback).has_value());

	finishFrame();
	device->waitIdle();
	EXPECT_TRUE(device->takeReadback(readback).has_value());
	expectNoError();	// too early is not an error
}

TEST_F(D3D12Readback, ArrivesByItselfAFewFramesLater)
{
	const ReadbackHandle readback = record(kRed);
	finishFrame();

	// beginFrame() waits for the frame kFramesInFlight before: by then the copy is done.
	std::optional<ReadbackData> data;
	for (std::uint32_t i = 0; i < lattice::rhi::kFramesInFlight && !data; ++i) {
		record(kCyan);
		finishFrame();
		data = device->takeReadback(readback);
	}
	ASSERT_TRUE(data.has_value());
	EXPECT_EQ(pixelAt(*data, 0, 0), kRedPixel);	// the frame that asked, not the later ones
	expectNoError();
}

TEST_F(D3D12Readback, TwoCopiesOfAFrameAreIndependent)
{
	ReadbackHandle before;
	const ReadbackHandle after = record(kRed, [&](TextureHandle backBuffer) {
		list->barrier(backBuffer, ResourceState::RenderTarget, ResourceState::CopySource);
		before = list->readTexture(backBuffer);
		list->barrier(backBuffer, ResourceState::CopySource, ResourceState::RenderTarget);
		list->clearRenderTarget(backBuffer, kCyan);
	});
	finishFrame();
	device->waitIdle();

	EXPECT_NE(before, after);
	const std::optional<ReadbackData> second = device->takeReadback(after);
	const std::optional<ReadbackData> first = device->takeReadback(before);
	ASSERT_TRUE(first.has_value());
	ASSERT_TRUE(second.has_value());
	EXPECT_EQ(pixelAt(*first, 0, 0), kRedPixel);
	EXPECT_EQ(pixelAt(*second, 0, 0), kCyanPixel);
}

TEST_F(D3D12Readback, IsTakenOnlyOnce)
{
	const ReadbackHandle readback = record(kRed);
	finishFrame();
	device->waitIdle();
	ASSERT_TRUE(device->takeReadback(readback).has_value());
	expectNoError();

	EXPECT_FALSE(device->takeReadback(readback).has_value());
	EXPECT_NE(takeError().find("readback"), std::string::npos);
	device->destroy(readback);	// already released: ignored
	device->waitIdle();
	expectNoError();
}

TEST_F(D3D12Readback, TakingANullHandleIsAnError)
{
	EXPECT_FALSE(device->takeReadback({}).has_value());
	EXPECT_NE(takeError().find("readback"), std::string::npos);
}

TEST_F(D3D12Readback, CanBeDestroyedWithoutBeingTaken)
{
	const ReadbackHandle readback = record(kRed);
	finishFrame();
	device->destroy(readback);
	device->destroy(readback);	// twice: ignored
	device->destroy(ReadbackHandle{});
	expectNoError();

	EXPECT_FALSE(device->takeReadback(readback).has_value());
	takeError();
	device->waitIdle();			// releases it, once
	EXPECT_FALSE(device->takeReadback(readback).has_value());
	takeError();
}

TEST_F(D3D12Readback, CanBeDestroyedBeforeTheListIsSubmitted)
{
	const ReadbackHandle readback = record(kRed);
	device->destroy(readback);
	finishFrame();
	device->waitIdle();
	expectNoError();
}

TEST_F(D3D12Readback, RefusesATextureThatDoesNotExist)
{
	EXPECT_TRUE(refused([&](TextureHandle) { return list->readTexture({}); }).isNull());
	EXPECT_NE(takeError().find("destroyed texture"), std::string::npos);
}

TEST_F(D3D12Readback, RefusesADepthTarget)
{
	TextureDesc desc;
	desc.format = Format::D32Float;
	desc.width = 16;
	desc.height = 16;
	const TextureHandle depth = device->createTexture(desc);
	ASSERT_FALSE(depth.isNull());

	EXPECT_TRUE(refused([&](TextureHandle) { return list->readTexture(depth); }).isNull());
	EXPECT_NE(takeError().find("format"), std::string::npos);
}

TEST_F(D3D12Readback, RefusesALevelTheTextureDoesNotHave)
{
	EXPECT_TRUE(refused([&](TextureHandle backBuffer) { return list->readTexture(backBuffer, 1); }).isNull());
	EXPECT_NE(takeError().find("level 1"), std::string::npos);
}

TEST_F(D3D12Readback, TheDebugLayerHasNothingToSay)
{
	Microsoft::WRL::ComPtr<ID3D12InfoQueue> messages;
	if (FAILED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&messages))))
		GTEST_SKIP() << "no D3D12 debug layer";

	messages->ClearStoredMessages();
	for (int i = 0; i < 4; ++i) {
		const ReadbackHandle readback = record(kRed);
		finishFrame();
		if (i % 2 == 0)
			device->destroy(readback);
		else {
			device->waitIdle();
			EXPECT_TRUE(device->takeReadback(readback).has_value());
		}
	}
	device->waitIdle();

	for (UINT64 i = 0; i < messages->GetNumStoredMessages(); ++i) {
		SIZE_T length = 0;
		messages->GetMessage(i, nullptr, &length);
		std::vector<std::byte> storage(length);
		D3D12_MESSAGE* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
		messages->GetMessage(i, message, &length);
		if (message->Severity <= D3D12_MESSAGE_SEVERITY_WARNING)
			ADD_FAILURE() << message->pDescription;
	}
}
