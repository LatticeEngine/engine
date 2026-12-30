#pragma once

/// @file
/// One value, in bytes: the smallest piece of the .lscene and .lmaterial files (ADR-0029, section 5).
///
/// Layout, little-endian:
///
/// | Part  | What it holds                                 | Bytes    |
/// |-------|-----------------------------------------------|----------|
/// | Type  | a ValueType (u8)                              | 1        |
/// | Size  | how many bytes the value takes (u32)          | 4        |
/// | Value | see ValueType                                 | the size |
///
/// The size is written even when the type gives it: a reader can then step over a type that it does not know.

#include <cstdint>
#include <optional>
#include <string>

#include "IO/ByteReader.h"
#include "IO/ByteWriter.h"
#include "Scene/Fields.h"

namespace lattice::asset {
	/// The type of a value in a file. These numbers are in the files that exist: never change one, only add others.
	enum class ValueType : std::uint8_t {
		Bool = 1,	///< 1 byte: 0 or 1
		Int32 = 2,	///< 4 bytes, the ones of the u32 with the same bits
		UInt32 = 3,	///< 4 bytes
		Float = 4,	///< 4 bytes
		Vec2 = 5,	///< 2 floats: x, y
		Vec3 = 6,	///< 3 floats: x, y, z
		Vec4 = 7,	///< 4 floats: x, y, z, w
		Quat = 8,	///< 4 floats: x, y, z, w
		Text = 9	///< its characters, without a final zero
	};

	/// A value and its name: "intensity", 800.
	struct FieldData {
		std::string name;
		scene::FieldValue value;

		bool operator==(const FieldData&) const = default;
	};

	/// Adds the type, the size and the value to out.
	void writeValue(io::ByteWriter& out, const scene::FieldValue& value);

	/// Reads what writeValue wrote. The file can be damaged, or come from another version of the engine: anything can be in it.
	///
	/// The numbers are not checked, a float can be infinite: scene::Field::write does it.
	/// @return Nothing if the value cannot be used: an unknown type, a size that is not the one of the type, or a bool other than 0
	/// and 1. in is then after the value, and the next one can be read. Nothing either if the file is cut: in.isPastEnd() is true.
	[[nodiscard]] std::optional<scene::FieldValue> readValue(io::ByteReader& in);

	/// Adds the name, then the value as writeValue.
	void writeField(io::ByteWriter& out, const FieldData& field);
	/// Reads what writeField wrote. Returns nothing in the same cases as readValue: check in.isPastEnd() to know which one.
	[[nodiscard]] std::optional<FieldData> readField(io::ByteReader& in);
}
