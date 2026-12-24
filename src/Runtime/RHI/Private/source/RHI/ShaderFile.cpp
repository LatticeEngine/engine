#include "RHI/ShaderFile.h"

#include <array>
#include <cassert>
#include <limits>

#include "Logging/Logger.h"

namespace lattice::rhi {
	namespace {
		/// Sizes of the fixed parts of the layout (see ShaderFile.h).
		constexpr std::size_t kHeaderSize = 16;
		constexpr std::size_t kBindingSize = 8;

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

		/// Reads the layout's fields one after the other. The caller checks the sizes first:
		/// reading past the end is a bug, caught by the asserts.
		class ByteReader {
		public:
			explicit ByteReader(std::span<const std::byte> bytes) noexcept : _bytes(bytes) {}

			std::uint8_t readU8() noexcept
			{
				assert(_offset < _bytes.size());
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

			/// The next count bytes, as a view into the buffer.
			std::span<const std::byte> readBytes(std::size_t count) noexcept
			{
				assert(count <= _bytes.size() - _offset);
				const std::span<const std::byte> part = _bytes.subspan(_offset, count);
				_offset += count;
				return part;
			}

		private:
			std::span<const std::byte> _bytes;
			std::size_t _offset = 0;
		};

		/// Stage values a file may hold: the ones ShaderStage defines.
		bool isKnownStage(std::uint8_t value) noexcept
		{
			return value <= static_cast<std::uint8_t>(ShaderStage::Compute);
		}

		/// Binding kinds a file may hold: the ones ShaderBindingKind defines.
		constexpr std::uint8_t kBindingKindCount = static_cast<std::uint8_t>(ShaderBindingKind::Sampler) + 1;
	}

	std::vector<std::byte> encodeShaderFile(const ShaderBytecode& shader, ShaderFormat format)
	{
		assert(shader.bindings.size() <= std::numeric_limits<std::uint16_t>::max());
		assert(shader.code.size() <= std::numeric_limits<std::uint32_t>::max());

		std::vector<std::byte> out;
		out.reserve(kHeaderSize + kBindingSize * shader.bindings.size() + shader.code.size());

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
			appendU16(out, 0);	// reserved
			appendU32(out, binding.size);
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

		// The parts must fill the file exactly: nothing missing, nothing after the bytecode.
		const std::uint64_t announced = kHeaderSize + std::uint64_t{kBindingSize} * bindingCount + codeSize;
		if (announced != bytes.size()) {
			LATTICE_LOG_ERROR(Renderer, "Shader file {} is {} bytes, its header announces {} ({} bindings, {} bytes of bytecode)",
				sourceName, bytes.size(), announced, bindingCount, codeSize);
			return std::nullopt;
		}

		ShaderBytecode shader;
		shader.stage = static_cast<ShaderStage>(stage);

		// Bindings
		shader.bindings.reserve(bindingCount);
		std::array<std::uint32_t, kBindingKindCount> usedSlots{};	// per kind, bit N set once slot N is seen
		for (std::uint16_t i = 0; i < bindingCount; ++i) {
			const std::uint8_t kindValue = reader.readU8();
			const std::uint8_t slot = reader.readU8();
			reader.readU16();	// reserved
			const std::uint32_t size = reader.readU32();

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
			if (usedSlots[kindValue] & (1u << slot)) {
				LATTICE_LOG_ERROR(Renderer, "Shader file {}: slot {}{} is listed twice", sourceName, letter, slot);
				return std::nullopt;
			}
			usedSlots[kindValue] |= 1u << slot;

			shader.bindings.push_back(ShaderBinding{kind, slot, size});
		}

		// Bytecode
		const std::span<const std::byte> code = reader.readBytes(codeSize);
		shader.code.assign(code.begin(), code.end());
		return shader;
	}
}
