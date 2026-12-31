#include <gtest/gtest.h>

#include "RHI/Format.h"

// ADR-0026, section 5: a compressed format is measured by blocks of 4 x 4 pixels, the others by pixels.

namespace
{
	using lattice::rhi::Format;
	using lattice::rhi::blockSize;
	using lattice::rhi::bytesPerPixel;

	static_assert(blockSize(Format::BC7Unorm) == 16, "usable at compile time");
}

TEST(Format, CompressedFormatsHaveBlocksAndNoPixelSize)
{
	for (const Format format : { Format::BC5Unorm, Format::BC7Unorm, Format::BC7UnormSrgb }) {
		EXPECT_EQ(blockSize(format), 16u) << static_cast<int>(format);
		EXPECT_EQ(bytesPerPixel(format), 0u) << static_cast<int>(format);
	}
}

TEST(Format, TheOthersHaveAPixelSizeAndNoBlocks)
{
	EXPECT_EQ(blockSize(Format::BGRA8UnormSrgb), 0u);
	EXPECT_EQ(bytesPerPixel(Format::BGRA8UnormSrgb), 4u);
	EXPECT_EQ(blockSize(Format::R8Unorm), 0u);
	EXPECT_EQ(bytesPerPixel(Format::R8Unorm), 1u);
	// From RGBA8Unorm, the first after Unknown, to RG16Float, the last before the compressed ones.
	for (int value = 1; value <= 10; ++value) {
		EXPECT_EQ(blockSize(static_cast<Format>(value)), 0u) << value;
		EXPECT_GT(bytesPerPixel(static_cast<Format>(value)), 0u) << value;
	}
}

TEST(Format, UnknownHasNeither)
{
	EXPECT_EQ(blockSize(Format::Unknown), 0u);
	EXPECT_EQ(bytesPerPixel(Format::Unknown), 0u);
}
