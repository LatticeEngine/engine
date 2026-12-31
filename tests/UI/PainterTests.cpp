#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "Math/Vector.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Readback.h"
#include "RHI/Texture.h"
#include "Support/DeviceTest.h"
#include "UI/DrawList.h"
#include "UI/Painter.h"
#include "UI/Rect.h"

// ADR-0029, section 7: the rectangles of an interface, drawn over an image. These tests run on each backend.

namespace {
	using lattice::math::Vec2;
	using lattice::math::Vec4;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::TextureDesc;
	using lattice::rhi::TextureHandle;
	using lattice::ui::DrawList;
	using lattice::ui::Painter;
	using lattice::ui::Rect;

	// Not a square: width and height cannot be mixed up.
	constexpr std::uint32_t kWidth = 32;
	constexpr std::uint32_t kHeight = 16;
	const Vec4 kBlue(0.0f, 0.0f, 1.0f, 1.0f);
	const Vec4 kRed(1.0f, 0.0f, 0.0f, 1.0f);
	const Vec4 kGreen(0.0f, 1.0f, 0.0f, 1.0f);

	class GpuPainter : public lattice::tests::DeviceTest {
	protected:
		// Direct3D 12 clears faster to the colour given at the creation. It does not matter here.
		GpuPainter() { allowMessage("The clear values do not match"); }

		void SetUp() override
		{
			DeviceTest::SetUp();
			if (IsSkipped() || device == nullptr)
				return;
			TextureDesc desc;
			desc.usage = lattice::rhi::TextureUsage::RenderTarget;
			desc.format = Format::RGBA8Unorm;
			desc.width = kWidth;
			desc.height = kHeight;
			desc.name = "Painter target";
			target = device->createTexture(desc);
			ASSERT_FALSE(target.isNull());
			rects.begin(Vec2(static_cast<float>(kWidth), static_cast<float>(kHeight)));
		}

		void TearDown() override
		{
			if (device != nullptr)
				device->destroy(target);
			DeviceTest::TearDown();
		}

		// One frame: a blue image, then what rects holds.
		ReadbackHandle drawFrame(Painter& painter)
		{
			device->beginFrame();
			list->begin();
			list->clearRenderTarget(target, kBlue);
			painter.draw(*list, target, kWidth, kHeight, rects);
			list->barrier(target, ResourceState::RenderTarget, ResourceState::CopySource);
			const ReadbackHandle readback = list->readTexture(target);
			list->barrier(target, ResourceState::CopySource, ResourceState::RenderTarget);
			list->end();
			device->submit(*list);
			device->endFrame();
			return readback;
		}

		ReadbackData read(ReadbackHandle readback)
		{
			device->waitIdle();
			std::optional<ReadbackData> data = device->takeReadback(readback);
			if (!data) {
				ADD_FAILURE() << "nothing was read back";
				return {};
			}
			return std::move(*data);
		}

		// The image of rects, drawn in one frame.
		ReadbackData draw()
		{
			Painter painter(*device, Format::RGBA8Unorm);
			return read(drawFrame(painter));
		}

		TextureHandle target;
		DrawList rects;
	};

	// From 0 to 1.
	Vec4 pixel(const ReadbackData& image, std::uint32_t x, std::uint32_t y)
	{
		std::array<float, 4> color{};
		for (std::size_t i = 0; i < color.size(); ++i)
			color[i] = static_cast<float>(std::to_integer<int>(image.pixels.at((static_cast<std::size_t>(y) * image.width + x) * 4 + i))) / 255.0f;
		return Vec4(color[0], color[1], color[2], color[3]);
	}

	void expectColor(const Vec4& color, const Vec4& expected)
	{
		constexpr float kTolerance = 2.01f / 255.0f;
		EXPECT_NEAR(color.x, expected.x, kTolerance) << "red";
		EXPECT_NEAR(color.y, expected.y, kTolerance) << "green";
		EXPECT_NEAR(color.z, expected.z, kTolerance) << "blue";
		EXPECT_NEAR(color.w, expected.w, kTolerance) << "alpha";
	}

	// The pixels of this colour are those of the rectangle: from left to right - 1, and from top to bottom - 1.
	void expectOnly(const ReadbackData& image, const Vec4& color, std::uint32_t left, std::uint32_t top, std::uint32_t right, std::uint32_t bottom)
	{
		int wrong = 0;
		for (std::uint32_t y = 0; y < kHeight; ++y)
			for (std::uint32_t x = 0; x < kWidth; ++x) {
				const bool isInside = x >= left && x < right && y >= top && y < bottom;
				if ((pixel(image, x, y) == color) != isInside && ++wrong == 1)
					ADD_FAILURE() << "the first wrong pixel is (" << x << ", " << y << ")";
			}
		EXPECT_EQ(wrong, 0) << "wrong pixels";
	}
}

TEST_P(GpuPainter, ARectangleIsAtItsPlace)
{
	rects.addRect({ 4.0f, 2.0f, 10.0f, 5.0f }, kRed);
	expectOnly(draw(), kRed, 4, 2, 14, 7);
}

TEST_P(GpuPainter, AnEmptyListChangesNothing)
{
	expectOnly(draw(), kBlue, 0, 0, kWidth, kHeight);
}

TEST_P(GpuPainter, AGlassLetsTheImageThrough)
{
	rects.addRect({ 0.0f, 0.0f, 16.0f, 16.0f }, Vec4(1.0f, 0.0f, 0.0f, 0.5f));
	const ReadbackData image = draw();
	expectColor(pixel(image, 8, 8), Vec4(0.5f, 0.0f, 0.5f, 1.0f));
	expectColor(pixel(image, 24, 8), kBlue);
}

TEST_P(GpuPainter, TheLastOneIsOnTop)
{
	rects.addRect({ 0.0f, 0.0f, 20.0f, 16.0f }, kRed);
	rects.addRect({ 10.0f, 0.0f, 20.0f, 16.0f }, kGreen);
	const ReadbackData image = draw();
	expectColor(pixel(image, 5, 8), kRed);
	expectColor(pixel(image, 15, 8), kGreen);
	expectColor(pixel(image, 25, 8), kGreen);
}

TEST_P(GpuPainter, AClipCutsWhatGoesOut)
{
	rects.pushClip({ 3.0f, 4.0f, 9.0f, 6.0f });
	rects.addRect({ 0.0f, 0.0f, 32.0f, 16.0f }, kRed);
	expectOnly(draw(), kRed, 3, 4, 12, 10);
}

TEST_P(GpuPainter, EachCommandHasItsTrianglesAndItsClip)
{
	rects.addRect({ 0.0f, 0.0f, 8.0f, 16.0f }, kRed);
	rects.pushClip({ 8.0f, 0.0f, 8.0f, 8.0f });
	rects.addRect({ 8.0f, 0.0f, 8.0f, 16.0f }, kGreen);
	rects.popClip();
	rects.addRect({ 24.0f, 0.0f, 8.0f, 16.0f }, kRed);
	const ReadbackData image = draw();
	expectColor(pixel(image, 4, 12), kRed);
	expectColor(pixel(image, 12, 4), kGreen);
	expectColor(pixel(image, 12, 12), kBlue);	// cut
	expectColor(pixel(image, 20, 4), kBlue);
	expectColor(pixel(image, 28, 12), kRed);
}

// Between two pixels, a clip cuts where a rectangle of the same size would stop.
TEST_P(GpuPainter, AClipIsRoundedAsARectangle)
{
	const Rect between{ 3.3f, 2.7f, 9.4f, 6.2f };	// to 12.7 and 8.9
	rects.pushClip(between);
	rects.addRect({ 0.0f, 0.0f, 32.0f, 16.0f }, kRed);
	expectOnly(draw(), kRed, 3, 3, 13, 9);
	rects.begin(Vec2(32.0f, 16.0f));
	rects.addRect(between, kRed);
	expectOnly(draw(), kRed, 3, 3, 13, 9);
}

// The buffers of the frame before are still read by the GPU: each frame must have its own colour.
TEST_P(GpuPainter, EachFrameHasItsOwnTriangles)
{
	Painter painter(*device, Format::RGBA8Unorm);
	std::vector<ReadbackHandle> images;
	constexpr int kFrames = 8;
	for (int i = 0; i < kFrames; ++i) {
		rects.begin(Vec2(32.0f, 16.0f));
		rects.addRect({ static_cast<float>(4 * i), 0.0f, 4.0f, 16.0f }, kRed);
		images.push_back(drawFrame(painter));
	}
	for (int i = 0; i < kFrames; ++i) {
		SCOPED_TRACE(i);
		const auto left = static_cast<std::uint32_t>(4 * i);
		expectOnly(read(images[static_cast<std::size_t>(i)]), kRed, left, 0, left + 4, 16);
	}
}

// More and more rectangles: the buffers become larger.
TEST_P(GpuPainter, AnyNumberOfRectangles)
{
	Painter painter(*device, Format::RGBA8Unorm);
	for (const int count : { 1, 5'000, 10, 20'000 }) {
		SCOPED_TRACE(count);
		rects.begin(Vec2(32.0f, 16.0f));
		for (int i = 0; i < count - 1; ++i)
			rects.addRect({ 0.0f, 0.0f, 8.0f, 8.0f }, kRed);
		rects.addRect({ 0.0f, 0.0f, 8.0f, 8.0f }, kGreen);	// the last one
		expectOnly(read(drawFrame(painter)), kGreen, 0, 0, 8, 8);
	}
}

LATTICE_TEST_ON_EACH_BACKEND(GpuPainter);
