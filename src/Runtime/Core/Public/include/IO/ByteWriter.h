#pragma once

/// @file
/// Writes the fields of a file one after the other, in memory. ByteReader reads them back.

#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace lattice::io {
	/// Builds a file field by field. Numbers are little-endian, the low byte first, whatever the machine:
	/// never a memcpy of a struct, whose padding and byte order depend on the compiler.
	class ByteWriter {
	public:
		/// Makes room for count bytes in all, so that the writes up to there do not move the others.
		void reserve(std::size_t count) { _bytes.reserve(count); }

		void writeU8(std::uint8_t value) { _bytes.push_back(std::byte{ value }); }

		void writeU16(std::uint16_t value)
		{
			writeU8(static_cast<std::uint8_t>(value & 0xFF));
			writeU8(static_cast<std::uint8_t>((value >> 8) & 0xFF));
		}

		void writeU32(std::uint32_t value)
		{
			for (int shift = 0; shift < 32; shift += 8)
				writeU8(static_cast<std::uint8_t>((value >> shift) & 0xFF));
		}

		void writeU64(std::uint64_t value)
		{
			writeU32(static_cast<std::uint32_t>(value & 0xFFFFFFFF));
			writeU32(static_cast<std::uint32_t>(value >> 32));
		}

		/// Its 32 bits unchanged: it is read back exactly the same.
		void writeFloat(float value) { writeU32(std::bit_cast<std::uint32_t>(value)); }

		/// The length in bytes (u16), then the characters, without a final zero.
		void writeName(std::string_view name)
		{
			assert(name.size() <= std::numeric_limits<std::uint16_t>::max());
			writeU16(static_cast<std::uint16_t>(name.size()));
			writeBytes(std::as_bytes(std::span(name)));
		}

		/// Only the bytes: the reader must know how many there are.
		void writeBytes(std::span<const std::byte> bytes) { _bytes.insert(_bytes.end(), bytes.begin(), bytes.end()); }

		/// The whole file. The writer is empty afterwards.
		[[nodiscard]] std::vector<std::byte> take() noexcept { return std::exchange(_bytes, {}); }

	private:
		std::vector<std::byte> _bytes;
	};
}
