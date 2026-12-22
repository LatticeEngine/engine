#pragma once

/// @file
/// The .shader container (ADR-0018, section 4): a header, the bindings found by reflection, then
/// the bytecode. Written by lattice_shader_tool at build time, read by loadShader.
///
/// Layout, little-endian, written field by field (never a memcpy of a struct, whose padding and
/// byte order depend on the compiler and the machine):
///
/// | Part     | Fields                                                                     | Bytes |
/// |----------|----------------------------------------------------------------------------|-------|
/// | Header   | magic "LTSH", version (u32), stage (u8), format (u8), binding count (u16), bytecode size (u32) | 16 |
/// | Bindings | per binding: kind (u8), slot (u8), reserved (u16, 0), size (u32)            | 8 each |
/// | Bytecode | the backend's bytecode, unchanged                                          | bytecode size |

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "RHI/Shader.h"

namespace lattice::rhi {
	/// The bytecode format inside a .shader file.
	enum class ShaderFormat : std::uint8_t {
		DXIL = 0,	///< D3D12; SPIR-V comes with the Vulkan backend
	};

	/// The first four bytes of every .shader file.
	inline constexpr std::array<char, 4> kShaderFileMagic{'L', 'T', 'S', 'H'};

	/// The layout version. Raised at every change of the layout: an older file is refused.
	inline constexpr std::uint32_t kShaderFileVersion = 1;

	/// Constant buffer slots a shader may use: registers b0 to b7.
	inline constexpr std::uint32_t kMaxConstantBufferSlots = 8;

	/// Builds the whole .shader file in memory, in the layout above.
	[[nodiscard]] std::vector<std::byte> encodeShaderFile(const ShaderBytecode& shader, ShaderFormat format);

	/// Reads a .shader file from its bytes. Returns nothing, and logs an error naming sourceName
	/// in category Renderer, if the file is not a valid .shader file of the expected format: wrong
	/// magic, unknown version, unknown stage, format or binding kind, a slot above
	/// kMaxConstantBufferSlots - 1, the same slot twice, or a size that does not match the parts.
	[[nodiscard]] std::optional<ShaderBytecode> decodeShaderFile(std::span<const std::byte> bytes, ShaderFormat expected, std::string_view sourceName);
}
