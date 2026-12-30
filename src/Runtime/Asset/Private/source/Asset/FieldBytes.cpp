#include "Asset/FieldBytes.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <variant>

namespace lattice::asset {
	namespace {
		// Before each value: what it is, and how many bytes it takes.
		void writeLabel(io::ByteWriter& out, ValueType type, std::uint32_t size)
		{
			out.writeU8(static_cast<std::uint8_t>(type));
			out.writeU32(size);
		}

		void write(io::ByteWriter& out, bool value)
		{
			writeLabel(out, ValueType::Bool, 1);
			out.writeU8(value);
		}

		void write(io::ByteWriter& out, float value)
		{
			writeLabel(out, ValueType::Float, 4);
			out.writeFloat(value);
		}

		void write(io::ByteWriter& out, std::int32_t value)
		{
			writeLabel(out, ValueType::Int32, 4);
			out.writeU32(static_cast<std::uint32_t>(value));
		}

		void write(io::ByteWriter& out, std::uint32_t value)
		{
			writeLabel(out, ValueType::UInt32, 4);
			out.writeU32(value);
		}

		void write(io::ByteWriter& out, const math::Vec2& value)
		{
			writeLabel(out, ValueType::Vec2, 8);
			out.writeFloat(value.x);
			out.writeFloat(value.y);
		}

		void write(io::ByteWriter& out, const math::Vec3& value)
		{
			writeLabel(out, ValueType::Vec3, 12);
			out.writeFloat(value.x);
			out.writeFloat(value.y);
			out.writeFloat(value.z);
		}

		void write(io::ByteWriter& out, const math::Vec4& value)
		{
			writeLabel(out, ValueType::Vec4, 16);
			out.writeFloat(value.x);
			out.writeFloat(value.y);
			out.writeFloat(value.z);
			out.writeFloat(value.w);
		}

		void write(io::ByteWriter& out, const math::Quat& value)
		{
			writeLabel(out, ValueType::Quat, 16);
			out.writeFloat(value.x);
			out.writeFloat(value.y);
			out.writeFloat(value.z);
			out.writeFloat(value.w);
		}

		void write(io::ByteWriter& out, const std::string& value)
		{
			writeLabel(out, ValueType::Text, static_cast<std::uint32_t>(value.size()));
			out.writeBytes(std::as_bytes(std::span(value)));
		}
	}

	void writeValue(io::ByteWriter& out, const scene::FieldValue& value)
	{
		// The write of the type that value holds.
		std::visit([&out](const auto& content) { write(out, content); }, value);
	}

	std::optional<scene::FieldValue> readValue(io::ByteReader& in)
	{
		const auto type = static_cast<ValueType>(in.readU8());
		const std::uint32_t size = in.readU32();

		io::ByteReader content(in.readBytes(size));	// in is now after the value, whatever it holds
		if (in.isPastEnd())		// the file is cut
			return std::nullopt;

		scene::FieldValue value;
		switch (type) {
		case ValueType::Float:
			value = content.readFloat();
			break;
		case ValueType::Bool: {
			const std::uint8_t byte = content.readU8();
			if (byte > 1)
				return std::nullopt;
			value = byte == 1;
			break;
		}
		case ValueType::Int32:
			value = static_cast<std::int32_t>(content.readU32());
			break;
		case ValueType::UInt32:
			value = content.readU32();
			break;
		// Their numbers one by one: the order in which the arguments of a call are computed is not fixed.
		case ValueType::Vec2: {
			const float x = content.readFloat();
			const float y = content.readFloat();
			value = math::Vec2(x, y);
			break;
		}
		case ValueType::Vec3: {
			const float x = content.readFloat();
			const float y = content.readFloat();
			const float z = content.readFloat();
			value = math::Vec3(x, y, z);
			break;
		}
		case ValueType::Vec4: {
			const float x = content.readFloat();
			const float y = content.readFloat();
			const float z = content.readFloat();
			const float w = content.readFloat();
			value = math::Vec4(x, y, z, w);
			break;
		}
		case ValueType::Quat: {
			const float x = content.readFloat();
			const float y = content.readFloat();
			const float z = content.readFloat();
			const float w = content.readFloat();
			value = math::Quat(x, y, z, w);
			break;
		}
		case ValueType::Text: {
			const std::span<const std::byte> characters = content.readBytes(size);
			value = std::string(reinterpret_cast<const char*>(characters.data()), characters.size());
			break;
		}
		default:		// written by a newer engine
			return std::nullopt;
		}

		// The size was not the one of the type.
		if (content.isPastEnd() || content.remaining() != 0)
			return std::nullopt;
		return value;
	}

	void writeField(io::ByteWriter& out, const FieldData& field)
	{
		out.writeName(field.name);
		writeValue(out, field.value);
	}

	std::optional<FieldData> readField(io::ByteReader& in)
	{
		std::string name = in.readName();
		std::optional<scene::FieldValue> value = readValue(in);

		if (!value)
			return std::nullopt;

		return FieldData({ name, *value });
	}
}
