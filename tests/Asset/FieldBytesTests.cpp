#include <gtest/gtest.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "Asset/FieldBytes.h"

// ADR-0029, section 5: one value of a component, in bytes.

namespace {
	using lattice::io::ByteReader;
	using lattice::io::ByteWriter;
	using lattice::math::Quat;
	using lattice::math::Vec2;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::scene::FieldValue;

	std::vector<std::byte> bytesOf(const FieldValue& value)
	{
		ByteWriter out;
		lattice::asset::writeValue(out, value);
		return out.take();
	}

	std::vector<std::byte> bytes(std::initializer_list<int> values)
	{
		std::vector<std::byte> result;
		for (const int value : values)
			result.push_back(static_cast<std::byte>(value));
		return result;
	}

	// One of each type, and the ends of their ranges.
	std::vector<FieldValue> samples()
	{
		return {
			true, false,
			std::int32_t{ 0 }, std::int32_t{ -1 }, std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max(),
			std::uint32_t{ 7 }, std::numeric_limits<std::uint32_t>::max(),
			0.1f, -0.0f, std::numeric_limits<float>::max(), std::numeric_limits<float>::denorm_min(),
			Vec2(1.0f, -2.0f), Vec3(1.0f, -2.0f, 3.5f), Vec4(1.0f, -2.0f, 3.5f, 0.1f),
			Quat(0.1f, 0.2f, 0.3f, 0.9f),
			std::string(), std::string("Point"), std::string("\xC3\xA9t\xC3\xA9"), std::string("a\0b", 3)
		};
	}

	// Not a value of this type that could be used, but the next one is still found.
	void expectSteppedOver(std::vector<std::byte> file)
	{
		const std::vector<std::byte> next = bytesOf(std::uint32_t{ 42 });
		file.insert(file.end(), next.begin(), next.end());
		ByteReader in(file);
		EXPECT_FALSE(lattice::asset::readValue(in).has_value());
		EXPECT_FALSE(in.isPastEnd());
		EXPECT_EQ(lattice::asset::readValue(in), FieldValue(std::uint32_t{ 42 }));
	}
}

TEST(AssetFieldBytes, EachTypeIsReadBack)
{
	const std::vector<FieldValue> values = samples();
	for (std::size_t i = 0; i < values.size(); ++i) {
		const std::vector<std::byte> file = bytesOf(values[i]);
		ByteReader in(file);
		const std::optional<FieldValue> read = lattice::asset::readValue(in);
		ASSERT_TRUE(read.has_value()) << "sample " << i;
		EXPECT_EQ(*read, values[i]) << "sample " << i;	// its type too
		EXPECT_EQ(in.remaining(), 0u) << "sample " << i;
		EXPECT_FALSE(in.isPastEnd()) << "sample " << i;
	}
}

TEST(AssetFieldBytes, OneAfterTheOther)
{
	ByteWriter out;
	for (const FieldValue& value : samples())
		lattice::asset::writeValue(out, value);
	const std::vector<std::byte> file = out.take();
	ByteReader in(file);
	for (const FieldValue& value : samples())
		EXPECT_EQ(lattice::asset::readValue(in), value);
	EXPECT_EQ(in.remaining(), 0u);
}

// The layout of the files that exist: if this test fails, they can no longer be read.
TEST(AssetFieldBytes, TheLayoutDoesNotChange)
{
	EXPECT_EQ(bytesOf(true), bytes({ 1, 1, 0, 0, 0, 1 }));
	EXPECT_EQ(bytesOf(std::int32_t{ -2 }), bytes({ 2, 4, 0, 0, 0, 0xFE, 0xFF, 0xFF, 0xFF }));
	EXPECT_EQ(bytesOf(std::uint32_t{ 0x01020304 }), bytes({ 3, 4, 0, 0, 0, 4, 3, 2, 1 }));
	EXPECT_EQ(bytesOf(1.0f), bytes({ 4, 4, 0, 0, 0, 0, 0, 0x80, 0x3F }));
	EXPECT_EQ(bytesOf(Vec2(1.0f, 2.0f)), bytes({ 5, 8, 0, 0, 0, 0, 0, 0x80, 0x3F, 0, 0, 0, 0x40 }));
	EXPECT_EQ(bytesOf(Vec3(0.0f, 1.0f, 2.0f)), bytes({ 6, 12, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80, 0x3F, 0, 0, 0, 0x40 }));
	EXPECT_EQ(bytesOf(Vec4(0.0f, 0.0f, 1.0f, 2.0f)), bytes({ 7, 16, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80, 0x3F, 0, 0, 0, 0x40 }));
	EXPECT_EQ(bytesOf(Quat(0.0f, 0.0f, 1.0f, 2.0f)), bytes({ 8, 16, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80, 0x3F, 0, 0, 0, 0x40 }));
	EXPECT_EQ(bytesOf(std::string("Hi")), bytes({ 9, 2, 0, 0, 0, 'H', 'i' }));
}

// The length of a name is on 16 bits, not the one of a value.
TEST(AssetFieldBytes, ALongTextIsNotCut)
{
	const FieldValue text = std::string(70000, 'x');
	const std::vector<std::byte> file = bytesOf(text);
	ByteReader in(file);
	EXPECT_EQ(lattice::asset::readValue(in), text);
}

// Its 32 bits are kept: Field::write refuses it later.
TEST(AssetFieldBytes, ANumberIsNotChecked)
{
	const std::vector<std::byte> file = bytesOf(std::numeric_limits<float>::quiet_NaN());
	ByteReader in(file);
	const std::optional<FieldValue> read = lattice::asset::readValue(in);
	ASSERT_TRUE(read.has_value() && std::holds_alternative<float>(*read));
	EXPECT_EQ(std::bit_cast<std::uint32_t>(std::get<float>(*read)), std::bit_cast<std::uint32_t>(std::numeric_limits<float>::quiet_NaN()));
}

// Written by a newer engine.
TEST(AssetFieldBytes, AnUnknownTypeIsSteppedOver)
{
	expectSteppedOver(bytes({ 200, 3, 0, 0, 0, 1, 2, 3 }));
	expectSteppedOver(bytes({ 0, 0, 0, 0, 0 }));
	expectSteppedOver(bytes({ 10, 1, 0, 0, 0, 1 }));
}

TEST(AssetFieldBytes, AWrongSizeIsSteppedOver)
{
	expectSteppedOver(bytes({ 1, 0, 0, 0, 0 }));						// a bool without a byte
	expectSteppedOver(bytes({ 4, 3, 0, 0, 0, 1, 2, 3 }));				// too short for a float
	expectSteppedOver(bytes({ 4, 5, 0, 0, 0, 1, 2, 3, 4, 5 }));			// too long
	expectSteppedOver(bytes({ 6, 8, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8 }));	// a Vec3 of 2 floats
}

TEST(AssetFieldBytes, ABoolIsZeroOrOne)
{
	expectSteppedOver(bytes({ 1, 1, 0, 0, 0, 2 }));
}

TEST(AssetFieldBytes, AFileCutAnywhereIsRefused)
{
	for (const FieldValue& value : samples()) {
		const std::vector<std::byte> file = bytesOf(value);
		ASSERT_GE(file.size(), 5u);
		for (std::size_t size = 0; size < file.size(); ++size) {
			ByteReader in(std::span(file).first(size));
			EXPECT_FALSE(lattice::asset::readValue(in).has_value()) << size;
			EXPECT_TRUE(in.isPastEnd()) << size;
		}
	}
}

// 4 GB announced, 2 bytes there: nothing is made for them.
TEST(AssetFieldBytes, ASizeThatLiesIsRefused)
{
	const std::vector<std::byte> file = bytes({ 9, 0xFF, 0xFF, 0xFF, 0xFF, 'H', 'i' });
	ByteReader in(file);
	EXPECT_FALSE(lattice::asset::readValue(in).has_value());
	EXPECT_TRUE(in.isPastEnd());
}
