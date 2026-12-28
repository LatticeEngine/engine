#pragma once

/// @file
/// The .shader container (ADR-0018, section 4; ADR-0020, section 8; ADR-0021, section 6; ADR-0022, section 4; ADR-0025, section 6): a header, the
/// bindings found by reflection with their names, then the bytecode. Written by lattice_shader_tool at build time, read by loadShader.
///
/// Layout, little-endian, written field by field (never a memcpy of a struct, whose padding and
/// byte order depend on the compiler and the machine):
///
/// | Part     | Fields                                                                     | Bytes |
/// |----------|----------------------------------------------------------------------------|-------|
/// | Header   | magic "LTSH", version (u32), stage (u8), format (u8), binding count (u16), bytecode size (u32) | 16 |
/// | Bindings | per binding: kind (u8), slot (u8), member count (u16), size (u32), name, then its members | 10 each, plus the name and the members |
/// | Members  | per member: type (u8), offset (u32), name                                  | 7 each, plus the name |
/// | Bytecode | the backend's bytecode, unchanged                                          | bytecode size |
///
/// A name is its length in bytes (u16, counted above), then its characters, without a final zero.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "RHI/Shader.h"

namespace lattice::rhi {
	/// The bytecode format inside a .shader file. The numbers are written in the files.
	enum class ShaderFormat : std::uint8_t {
		DXIL = 0,	///< D3D12
		SPIRV = 1	///< Vulkan (ADR-0027, section 6)
	};

	/// The first four bytes of every .shader file.
	inline constexpr std::array<char, 4> kShaderFileMagic{'L', 'T', 'S', 'H'};

	/// The layout version. Raised at every change of the layout: an older file is refused.
	inline constexpr std::uint32_t kShaderFileVersion = 5;

	/// Constant buffer slots a shader may use: registers b0 to b7.
	inline constexpr std::uint32_t kMaxConstantBufferSlots = 8;
	/// Texture slots a shader may use, shared with the buffers it only reads: registers t0 to t23.
	inline constexpr std::uint32_t kMaxTextureSlots = 24;
	/// Sampler slots a shader may use: registers s0 to s7.
	inline constexpr std::uint32_t kMaxSamplerSlots = 8;
	/// Slots of the buffers and textures a shader may write: registers u0 to u7.
	inline constexpr std::uint32_t kMaxStorageSlots = 8;

	/// How many slots a kind of binding has; kinds with the same register letter share them.
	[[nodiscard]] constexpr std::uint32_t maxSlots(ShaderBindingKind kind) noexcept
	{
		switch (kind) {
		case ShaderBindingKind::ConstantBuffer: return kMaxConstantBufferSlots;
		case ShaderBindingKind::Texture:        return kMaxTextureSlots;
		case ShaderBindingKind::Sampler:        return kMaxSamplerSlots;
		case ShaderBindingKind::Buffer:         return kMaxTextureSlots;
		case ShaderBindingKind::StorageBuffer:  return kMaxStorageSlots;
		case ShaderBindingKind::StorageTexture: return kMaxStorageSlots;
		case ShaderBindingKind::TextureCube:    return kMaxTextureSlots;
		case ShaderBindingKind::StorageTextureArray: return kMaxStorageSlots;
		}
		return 0;
	}

	/// The letter of a kind's registers in HLSL: 't' for t3. With the slot, it says which place a
	/// binding takes.
	[[nodiscard]] constexpr char registerLetter(ShaderBindingKind kind) noexcept
	{
		switch (kind) {
		case ShaderBindingKind::ConstantBuffer: return 'b';
		case ShaderBindingKind::Texture:        return 't';
		case ShaderBindingKind::Sampler:        return 's';
		case ShaderBindingKind::Buffer:         return 't';
		case ShaderBindingKind::StorageBuffer:  return 'u';
		case ShaderBindingKind::StorageTexture: return 'u';
		case ShaderBindingKind::TextureCube:    return 't';
		case ShaderBindingKind::StorageTextureArray: return 'u';
		}
		return '?';
	}

	/// The binding number of a register in Vulkan, which has one row of numbers where HLSL has four letters
	/// (ADR-0027, section 6): b0-b7 are 0-7, t0-t23 are 8-31, s0-s7 are 32-39 and u0-u7 are 40-47. The shifts
	/// given to DXC when it writes the SPIR-V must be the same.
	/// @param slot Less than maxSlots(kind).
	[[nodiscard]] constexpr std::uint32_t spirvBinding(ShaderBindingKind kind, std::uint32_t slot) noexcept
	{
		// Each letter starts where the one before ends.
		constexpr std::uint32_t firstTexture = kMaxConstantBufferSlots;
		constexpr std::uint32_t firstSampler = firstTexture + kMaxTextureSlots;
		constexpr std::uint32_t firstStorage = firstSampler + kMaxSamplerSlots;

		switch (registerLetter(kind)) {
		case 'b': return slot;
		case 't': return firstTexture + slot;
		case 's': return firstSampler + slot;
		case 'u': return firstStorage + slot;
		}
		return 0;
	}

	/// Builds the whole .shader file in memory, in the layout above.
	[[nodiscard]] std::vector<std::byte> encodeShaderFile(const ShaderBytecode& shader, ShaderFormat format);

	/// Reads a .shader file from its bytes. Returns nothing, and logs an error naming sourceName
	/// in category Renderer, if the file is not a valid .shader file of the expected format: wrong
	/// magic, unknown version, unknown stage, format or binding kind, a slot past the last one of its
	/// kind, the same register twice, a member of an unknown type or outside its buffer, or a
	/// size that does not match the parts.
	[[nodiscard]] std::optional<ShaderBytecode> decodeShaderFile(std::span<const std::byte> bytes, ShaderFormat expected, std::string_view sourceName);
}
