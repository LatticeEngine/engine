#pragma once

/// @file
/// Reads back the fields of a file written with ByteWriter.

#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace lattice::io {
	/// Reads the fields of a file one after the other, as ByteWriter wrote them. Past the end, a read gives
	/// zeros and isPastEnd() becomes true for good: the caller checks it once after several reads.
	class ByteReader {
	public:
		explicit ByteReader(std::span<const std::byte> bytes) noexcept : _bytes(bytes) {}

		std::uint8_t readU8() noexcept
		{
			if (_offset >= _bytes.size()) {
				_isPastEnd = true;
				return 0;
			}
			return std::to_integer<std::uint8_t>(_bytes[_offset++]);
		}

		/// Little-endian: the low byte first.
		std::uint16_t readU16() noexcept
		{
			const std::uint16_t low = readU8();
			const std::uint16_t high = readU8();
			return static_cast<std::uint16_t>(low | (high << 8));
		}

		/// Little-endian: the low byte first.
		std::uint32_t readU32() noexcept
		{
			std::uint32_t value = 0;
			for (int shift = 0; shift < 32; shift += 8) {
				value |= static_cast<std::uint32_t>(readU8()) << shift;
			}
			return value;
		}

		/// Little-endian: the low byte first.
		std::uint64_t readU64() noexcept
		{
			const std::uint64_t low = readU32();
			const std::uint64_t high = readU32();
			return low | (high << 32);
		}

		/// Its 32 bits unchanged, as they were written.
		float readFloat() noexcept { return std::bit_cast<float>(readU32()); }

		/// The next count bytes, as a view into the buffer; none if fewer are left.
		std::span<const std::byte> readBytes(std::size_t count) noexcept
		{
			if (count > remaining()) {
				_isPastEnd = true;
				return {};
			}
			const std::span<const std::byte> part = _bytes.subspan(_offset, count);
			_offset += count;
			return part;
		}

		/// Its length, then its characters.
		std::string readName()
		{
			const std::span<const std::byte> characters = readBytes(readU16());
			return std::string(reinterpret_cast<const char*>(characters.data()), characters.size());
		}

		/// The bytes not read yet.
		std::size_t remaining() const noexcept { return _bytes.size() - _offset; }
		/// Whether a read asked for more bytes than there were.
		bool isPastEnd() const noexcept { return _isPastEnd; }

	private:
		std::span<const std::byte> _bytes;
		std::size_t _offset = 0;
		bool _isPastEnd = false;
	};
}
