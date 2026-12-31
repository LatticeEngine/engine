#pragma once

/// @file
/// Textures: images in GPU memory, described by a TextureDesc and created by
/// Device::createTexture (ADR-0019, section 2; ADR-0020, section 2).

#include <algorithm>
#include <bit>
#include <cstdint>
#include <span>
#include <string_view>

#include "Math/Vector.h"
#include "RHI/Format.h"
#include "RHI/Handle.h"

namespace lattice::rhi {
	/// The largest width or height of a texture, in pixels: the limit of Direct3D 12.
	inline constexpr std::uint32_t kMaxTextureSize = 16384;

	/// How many levels a texture of this size can have, down to 1 x 1: 1 + log2 of its larger side.
	[[nodiscard]] constexpr std::uint32_t maxTextureLevels(std::uint32_t width, std::uint32_t height) noexcept
	{
		return static_cast<std::uint32_t>(std::bit_width(std::max(width, height)));
	}

	/// What a texture is for. It decides how the backend creates it and where it can be bound.
	enum class TextureUsage : std::uint8_t {
		DepthTarget = 0,	///< the depth of each pixel drawn, to hide what is behind; the shaders can read it too, with a barrier between the two (ADR-0022)
		Sampled = 1,		///< an image the shaders read, filled once at its creation (ADR-0020)
		RenderTarget = 2,	///< drawn into, then read by the shaders, with a barrier between the two (ADR-0021)
		/// Written by compute shaders, then read by the shaders, with a barrier between the two. Created in
		/// the ShaderRead state, it keeps its state from one command list to the next. Its pixels have no
		/// defined value until a shader writes them (ADR-0022, section 3).
		Storage = 3
	};

	/// The pixels of one level of a texture: level 0 is the full image, each next one (a mipmap) is
	/// half as wide and half as high, never less than 1 pixel.
	struct TextureLevel {
		const void* data{ nullptr };	///< the rows from top to bottom, copied by createTexture
		std::uint32_t rowPitch{ 0 };	///< bytes from one row to the next, a row of blocks for a compressed format; 0: nothing between them
	};

	/// Everything needed to create a texture.
	struct TextureDesc {
		TextureUsage usage{ TextureUsage::DepthTarget };
		Format format{ Format::Unknown };	///< of one pixel; D32Float for a depth target, RGBA8Unorm, RGBA8UnormSrgb, R8Unorm or a compressed one for a sampled texture, the first two, BGRA8UnormSrgb, RGBA16Float or RG16Float for a render target, RGBA8Unorm, RGBA16Float, R32Float or R32Uint for a storage texture
		std::uint32_t width{ 0 };			///< in pixels, from 1 to kMaxTextureSize; a multiple of 4 for a compressed format
		std::uint32_t height{ 0 };			///< in pixels, as width
		/// The pixels of a sampled texture, from the full image down: one level is enough, and the
		/// chain can stop before 1 x 1, but not go past it (maxTextureLevels). Empty for the others.
		std::span<const TextureLevel> levels;
		/// For a Storage texture: how many levels it has, from 1 to maxTextureLevels. A shader writes one at
		/// a time.
		std::uint32_t levelCount{ 1 };
		/// For a square Storage texture: six of them, seen from the centre of a cube (ADR-0025, section 6). A
		/// shader reads it by a direction, through a TextureCube, and the filtering goes across the edges. A
		/// compute shader writes the six faces of a level at once, through a RWTexture2DArray, in the order +X,
		/// -X, +Y, -Y, +Z, -Z.
		bool isCube{ false };
		/// For a RenderTarget: the colour clearRenderTarget will give it. Another one works, but can be
		/// slower, and the D3D12 debug layer warns about it.
		math::Vec4 clearColor{ 0.0f, 0.0f, 0.0f, 1.0f };
		std::string_view name;				///< shown by PIX and RenderDoc (ADR-0016, section 7); optional
	};

	/// Whether a texture can be created from desc: the rules above, the same for all the backends. Logs what is wrong. For the
	/// backends.
	[[nodiscard]] bool isValid(const TextureDesc& desc);
	/// Whether CommandList::readTexture can copy a level of a texture of this format, which has levelCount levels. Logs what is
	/// wrong. For the backends.
	[[nodiscard]] bool canRead(TextureHandle texture, Format format, std::uint32_t level, std::uint32_t levelCount);
}
