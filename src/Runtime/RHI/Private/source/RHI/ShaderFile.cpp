#include "RHI/ShaderFile.h"

#include <array>
#include <cassert>
#include <limits>
#include <string>
#include <utility>

#include "Logging/Logger.h"

namespace lattice::rhi {
	namespace {
		/// Size of the fixed part of the layout (see ShaderFile.h).
		constexpr std::size_t kHeaderSize = 16;

		void appendU8(std::vector<std::byte>& out, std::uint8_t value)
		{
			out.push_back(std::byte{value});
		}

		/// Little-endian: the low byte first.
		void appendU16(std::vector<std::byte>& out, std::uint16_t value)
		{
			appendU8(out, static_cast<std::uint8_t>(value & 0xFF));
			appendU8(out, static_cast<std::uint8_t>((value >> 8) & 0xFF));
		}

		/// Little-endian: the low byte first.
		void appendU32(std::vector<std::byte>& out, std::uint32_t value)
		{
			for (int shift = 0; shift < 32; shift += 8) {
				appendU8(out, static_cast<std::uint8_t>((value >> shift) & 0xFF));
			}
		}

		/// A name: its length, then its characters.
		void appendName(std::vector<std::byte>& out, std::string_view name)
		{
			assert(name.size() <= std::numeric_limits<std::uint16_t>::max());
			appendU16(out, static_cast<std::uint16_t>(name.size()));
			for (char c : name) {
				appendU8(out, static_cast<std::uint8_t>(c));
			}
		}

		/// Reads the layout's fields one after the other. Past the end, a read gives zeros and
		/// isPastEnd() becomes true for good: the caller checks it once after several reads.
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

		/// Stage values a file may hold: the ones ShaderStage defines.
		bool isKnownStage(std::uint8_t value) noexcept
		{
			return value <= static_cast<std::uint8_t>(ShaderStage::Compute);
		}

		/// Binding kinds a file may hold: the ones ShaderBindingKind defines.
		constexpr std::uint8_t kBindingKindCount = static_cast<std::uint8_t>(ShaderBindingKind::StorageTextureArray) + 1;
		/// The same for ShaderValueType.
		constexpr std::uint8_t kValueTypeCount = static_cast<std::uint8_t>(ShaderValueType::Float4) + 1;

		/// Reads the members of a binding into it. Logs an error and returns false if one is wrong.
		bool readMembers(ByteReader& reader, std::uint16_t count, ShaderBinding& binding, std::string_view sourceName)
		{
			for (std::uint16_t i = 0; i < count; ++i) {
				const std::uint8_t typeValue = reader.readU8();
				ShaderMember member;
				member.offset = reader.readU32();
				member.name = reader.readName();

				if (reader.isPastEnd()) {
					LATTICE_LOG_ERROR(Renderer, "Shader file {} ends in the middle of the members of {}", sourceName, binding.name);
					return false;
				}
				if (typeValue >= kValueTypeCount) {
					LATTICE_LOG_ERROR(Renderer, "Shader file {}: member {} of {} has an unknown type {}", sourceName, member.name, binding.name, typeValue);
					return false;
				}
				member.type = static_cast<ShaderValueType>(typeValue);

				// Values are copied at this offset later: it must be inside the buffer.
				if (member.offset >= binding.size || valueSize(member.type) > binding.size - member.offset) {
					LATTICE_LOG_ERROR(Renderer, "Shader file {}: member {} at byte {} does not fit in the {} bytes of {}",
						sourceName, member.name, member.offset, binding.size, binding.name);
					return false;
				}
				binding.members.push_back(std::move(member));
			}
			return true;
		}
	}

	std::vector<std::byte> encodeShaderFile(const ShaderBytecode& shader, ShaderFormat format)
	{
		assert(shader.bindings.size() <= std::numeric_limits<std::uint16_t>::max());
		assert(shader.code.size() <= std::numeric_limits<std::uint32_t>::max());

		std::vector<std::byte> out;
		out.reserve(kHeaderSize + shader.code.size());	// the bindings are small next to the bytecode

		// Header
		for (char c : kShaderFileMagic) {
			appendU8(out, static_cast<std::uint8_t>(c));
		}
		appendU32(out, kShaderFileVersion);
		appendU8(out, static_cast<std::uint8_t>(shader.stage));
		appendU8(out, static_cast<std::uint8_t>(format));
		appendU16(out, static_cast<std::uint16_t>(shader.bindings.size()));
		appendU32(out, static_cast<std::uint32_t>(shader.code.size()));

		// Bindings
		for (const ShaderBinding& binding : shader.bindings) {
			appendU8(out, static_cast<std::uint8_t>(binding.kind));
			appendU8(out, binding.slot);
			assert(binding.members.size() <= std::numeric_limits<std::uint16_t>::max());
			appendU16(out, static_cast<std::uint16_t>(binding.members.size()));
			appendU32(out, binding.size);
			appendName(out, binding.name);
			for (const ShaderMember& member : binding.members) {
				appendU8(out, static_cast<std::uint8_t>(member.type));
				appendU32(out, member.offset);
				appendName(out, member.name);
			}
		}

		// Bytecode
		out.insert(out.end(), shader.code.begin(), shader.code.end());
		return out;
	}

	std::optional<ShaderBytecode> decodeShaderFile(std::span<const std::byte> bytes, ShaderFormat expected, std::string_view sourceName)
	{
		if (bytes.size() < kHeaderSize) {
			LATTICE_LOG_ERROR(Renderer, "Shader file {} is {} bytes, too small for its {}-byte header",
				sourceName, bytes.size(), kHeaderSize);
			return std::nullopt;
		}

		ByteReader reader{bytes};

		// Header
		for (char c : kShaderFileMagic) {
			if (reader.readU8() != static_cast<std::uint8_t>(c)) {
				LATTICE_LOG_ERROR(Renderer, "{} is not a shader file: its magic is not LTSH", sourceName);
				return std::nullopt;
			}
		}

		const std::uint32_t version = reader.readU32();
		if (version != kShaderFileVersion) {
			LATTICE_LOG_ERROR(Renderer, "Shader file {} has version {}, the engine reads version {}: rebuild the shaders",
				sourceName, version, kShaderFileVersion);
			return std::nullopt;
		}

		const std::uint8_t stage = reader.readU8();
		if (!isKnownStage(stage)) {
			LATTICE_LOG_ERROR(Renderer, "Shader file {} has an unknown stage {}", sourceName, stage);
			return std::nullopt;
		}

		const std::uint8_t format = reader.readU8();
		if (format != static_cast<std::uint8_t>(expected)) {
			LATTICE_LOG_ERROR(Renderer, "Shader file {} holds bytecode format {}, expected {}",
				sourceName, format, static_cast<std::uint8_t>(expected));
			return std::nullopt;
		}

		const std::uint16_t bindingCount = reader.readU16();
		const std::uint32_t codeSize = reader.readU32();

		ShaderBytecode shader;
		shader.stage = static_cast<ShaderStage>(stage);

		// Bindings
		// Per register letter, bit N set once slot N is seen. Not per kind: a texture and a buffer at t0
		// want the same place.
		std::array<std::uint32_t, 128> usedSlots{};
		for (std::uint16_t i = 0; i < bindingCount; ++i) {
			const std::uint8_t kindValue = reader.readU8();
			const std::uint8_t slot = reader.readU8();
			const std::uint16_t memberCount = reader.readU16();
			const std::uint32_t size = reader.readU32();
			std::string name = reader.readName();

			if (reader.isPastEnd()) {
				LATTICE_LOG_ERROR(Renderer, "Shader file {} ends in the middle of binding {} of {}", sourceName, i, bindingCount);
				return std::nullopt;
			}
			if (kindValue >= kBindingKindCount) {
				LATTICE_LOG_ERROR(Renderer, "Shader file {}: binding {} has an unknown kind {}", sourceName, i, kindValue);
				return std::nullopt;
			}
			const ShaderBindingKind kind = static_cast<ShaderBindingKind>(kindValue);
			const char letter = registerLetter(kind);
			if (slot >= maxSlots(kind)) {
				LATTICE_LOG_ERROR(Renderer, "Shader file {}: binding {} uses slot {}{}, the last slot is {}{}",
					sourceName, i, letter, slot, letter, maxSlots(kind) - 1);
				return std::nullopt;
			}
			std::uint32_t& usedOfLetter = usedSlots[static_cast<std::size_t>(letter)];
			if (usedOfLetter & (1u << slot)) {
				LATTICE_LOG_ERROR(Renderer, "Shader file {}: slot {}{} is listed twice", sourceName, letter, slot);
				return std::nullopt;
			}
			usedOfLetter |= 1u << slot;

			ShaderBinding binding{kind, slot, size, std::move(name), {}};
			if (!readMembers(reader, memberCount, binding, sourceName)) {
				return std::nullopt;
			}
			shader.bindings.push_back(std::move(binding));
		}

		// Bytecode: it must fill the rest of the file exactly.
		if (reader.remaining() != codeSize) {
			LATTICE_LOG_ERROR(Renderer, "Shader file {} has {} bytes of bytecode, its header announces {}",
				sourceName, reader.remaining(), codeSize);
			return std::nullopt;
		}
		const std::span<const std::byte> code = reader.readBytes(codeSize);
		shader.code.assign(code.begin(), code.end());
		return shader;
	}
}
