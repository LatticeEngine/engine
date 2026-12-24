#include <gtest/gtest.h>

#include "Math/Color.h"
#include "Math/Vector.h"

// ADR-0020, section 4: linear colours and sRGB.

namespace {
	using lattice::math::linearToSrgb;
	using lattice::math::srgbToLinear;
	using lattice::math::Vec4;
}

TEST(Color, BlackAndWhiteDoNotChange)
{
	EXPECT_FLOAT_EQ(srgbToLinear(0.0f), 0.0f);
	EXPECT_FLOAT_EQ(linearToSrgb(0.0f), 0.0f);
	EXPECT_NEAR(srgbToLinear(1.0f), 1.0f, 1e-6f);
	EXPECT_NEAR(linearToSrgb(1.0f), 1.0f, 1e-6f);
}

TEST(Color, KnownValues)
{
	// The middle grey of an image editor, 128 of 255, is about 22 % of the light.
	EXPECT_NEAR(srgbToLinear(128.0 / 255.0), 0.215861, 1e-6);
	EXPECT_NEAR(linearToSrgb(0.5), 0.735357, 1e-6);
	EXPECT_NEAR(linearToSrgb(0.2), 0.484529, 1e-6);
}

TEST(Color, TheStraightPartNearBlack)
{
	EXPECT_DOUBLE_EQ(srgbToLinear(0.02), 0.02 / 12.92);
	EXPECT_DOUBLE_EQ(linearToSrgb(0.002), 0.002 * 12.92);
	// The two parts of the curve meet, on both sides of the limit.
	EXPECT_NEAR(srgbToLinear(0.04045), srgbToLinear(0.0404501), 1e-6);
	EXPECT_NEAR(linearToSrgb(0.0031308), linearToSrgb(0.0031309), 1e-5);
}

TEST(Color, OneIsTheInverseOfTheOther)
{
	for (int byte = 0; byte <= 255; ++byte) {
		const float value = static_cast<float>(byte) / 255.0f;
		EXPECT_NEAR(linearToSrgb(srgbToLinear(value)), value, 1e-5f) << byte;
		EXPECT_NEAR(srgbToLinear(linearToSrgb(value)), value, 1e-5f) << byte;
	}
}

TEST(Color, AlwaysIncreases)
{
	for (int byte = 1; byte <= 255; ++byte)
		EXPECT_GT(srgbToLinear(byte / 255.0), srgbToLinear((byte - 1) / 255.0)) << byte;
}

TEST(Color, AVec4KeepsItsAlpha)
{
	const Vec4 linear = srgbToLinear(Vec4(0.02f, 0.5f, 1.0f, 0.5f));
	EXPECT_FLOAT_EQ(linear.x, srgbToLinear(0.02f));
	EXPECT_FLOAT_EQ(linear.y, srgbToLinear(0.5f));
	EXPECT_FLOAT_EQ(linear.z, srgbToLinear(1.0f));
	EXPECT_FLOAT_EQ(linear.w, 0.5f);

	const Vec4 srgb = linearToSrgb(linear);
	EXPECT_NEAR(srgb.x, 0.02f, 1e-6f);
	EXPECT_NEAR(srgb.y, 0.5f, 1e-6f);
	EXPECT_NEAR(srgb.z, 1.0f, 1e-6f);
	EXPECT_FLOAT_EQ(srgb.w, 0.5f);
}
