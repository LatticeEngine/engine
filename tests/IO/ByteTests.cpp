#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <vector>

#include "IO/ByteReader.h"
#include "IO/ByteWriter.h"

namespace {
	using lattice::io::ByteReader;
	using lattice::io::ByteWriter;

	std::vector<std::byte> bytesOf(std::initializer_list<int> values)
	{
		std::vector<std::byte> bytes;
		for (const int value : values)
			bytes.push_back(static_cast<std::byte>(value));
		return bytes;
	}
}

TEST(ByteWriter, NumbersHaveTheirLowByteFirst)
{
	ByteWriter writer;
	writer.writeU8(0x01);
	writer.writeU16(0x0203);
	writer.writeU32(0x04050607);
	writer.writeFloat(1.5f);	// 0x3FC00000
	EXPECT_EQ(writer.take(), bytesOf({ 0x01, 0x03, 0x02, 0x07, 0x06, 0x05, 0x04, 0x00, 0x00, 0xC0, 0x3F }));
	writer.writeU64(0x0102030405060708);
	const std::vector<std::byte> bytes = writer.take();
	EXPECT_EQ(bytes, bytesOf({ 8, 7, 6, 5, 4, 3, 2, 1 }));
	EXPECT_EQ(ByteReader(bytes).readU64(), 0x0102030405060708u);
}

TEST(ByteWriter, ANameHasItsLengthAndNoFinalZero)
{
	ByteWriter writer;
	writer.writeName("Car");
	writer.writeName("");
	EXPECT_EQ(writer.take(), bytesOf({ 3, 0, 'C', 'a', 'r', 0, 0 }));
}

TEST(ByteWriter, IsEmptyAfterTake)
{
	ByteWriter writer;
	writer.reserve(100);
	EXPECT_TRUE(writer.take().empty());	// room, not bytes
	writer.writeU8(1);
	EXPECT_EQ(writer.take().size(), 1u);
	EXPECT_TRUE(writer.take().empty());
	writer.writeU8(2);
	EXPECT_EQ(writer.take(), bytesOf({ 2 }));
}

TEST(ByteReader, ReadsBackWhatWasWritten)
{
	const std::vector<std::byte> block = bytesOf({ 9, 8, 7 });
	const std::string longest(std::numeric_limits<std::uint16_t>::max(), 'x');
	ByteWriter writer;
	writer.writeU8(255);
	writer.writeU16(65535);
	writer.writeU32(0xFEDCBA98);
	writer.writeName("Roue \xC3\xA9");	// UTF-8
	writer.writeName(longest);
	writer.writeBytes(block);
	const std::vector<std::byte> bytes = writer.take();

	ByteReader reader{ bytes };
	EXPECT_EQ(reader.readU8(), 255u);
	EXPECT_EQ(reader.readU16(), 65535u);
	EXPECT_EQ(reader.readU32(), 0xFEDCBA98u);
	EXPECT_EQ(reader.readName(), "Roue \xC3\xA9");
	EXPECT_EQ(reader.readName(), longest);
	EXPECT_EQ(reader.remaining(), 3u);
	const std::span<const std::byte> part = reader.readBytes(3);
	EXPECT_EQ(std::vector<std::byte>(part.begin(), part.end()), block);
	EXPECT_EQ(reader.remaining(), 0u);
	EXPECT_FALSE(reader.isPastEnd());
}

TEST(ByteReader, AFloatKeepsAllItsBits)
{
	using Limits = std::numeric_limits<float>;
	const std::array values{ 0.0f, -0.0f, 0.1f, -1234.5678f, Limits::min(), Limits::max(), Limits::denorm_min(), Limits::infinity(), Limits::quiet_NaN() };
	ByteWriter writer;
	for (const float value : values)
		writer.writeFloat(value);
	const std::vector<std::byte> bytes = writer.take();
	ByteReader reader{ bytes };
	// The bits and not the values: 0 is equal to -0, and a NaN to nothing.
	for (const float value : values)
		EXPECT_EQ(std::bit_cast<std::uint32_t>(reader.readFloat()), std::bit_cast<std::uint32_t>(value)) << value;
}

TEST(ByteReader, PastTheEndItGivesZerosAndRemembersIt)
{
	const std::vector<std::byte> bytes = bytesOf({ 1, 2, 3 });
	ByteReader reader{ bytes };
	EXPECT_TRUE(reader.readBytes(4).empty());	// not the 3 there are
	EXPECT_TRUE(reader.isPastEnd());
	EXPECT_EQ(reader.remaining(), 3u);
	EXPECT_EQ(reader.readU16(), 0x0201u);
	EXPECT_TRUE(reader.isPastEnd());	// for good

	ByteReader cut{ bytes };
	cut.readU32();
	EXPECT_TRUE(cut.isPastEnd());
	EXPECT_EQ(cut.readFloat(), 0.0f);

	// A name whose length says more than there is.
	const std::vector<std::byte> name = bytesOf({ 5, 0, 'C', 'a', 'r' });
	ByteReader names{ name };
	EXPECT_EQ(names.readName(), "");
	EXPECT_TRUE(names.isPastEnd());

	ByteReader empty{ {} };
	EXPECT_FALSE(empty.isPastEnd());
	EXPECT_EQ(empty.readU8(), 0u);
	EXPECT_TRUE(empty.isPastEnd());
}
