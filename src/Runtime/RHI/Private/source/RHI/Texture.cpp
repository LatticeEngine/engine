#include "RHI/Texture.h"

#include <algorithm>
#include <cstddef>

#include "Logging/Logger.h"

namespace lattice::rhi {
	namespace {
		bool isValidDepthTarget(const TextureDesc& desc)
		{
			if (desc.format != Format::D32Float)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the format of a depth target must be D32Float", desc.name);
				return false;
			}

			if (!desc.levels.empty())
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": a depth target takes no levels, it is drawn into", desc.name);
				return false;
			}
			return true;
		}

		bool isValidSampled(const TextureDesc& desc)
		{
			const std::uint32_t block = blockSize(desc.format);	// 0: not compressed
			if (block == 0 && desc.format != Format::RGBA8Unorm && desc.format != Format::RGBA8UnormSrgb && desc.format != Format::R8Unorm)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the format of a sampled texture must be RGBA8Unorm, RGBA8UnormSrgb, R8Unorm, BC5Unorm, BC7Unorm or BC7UnormSrgb", desc.name);
				return false;
			}

			// Only the full image: a smaller level can end inside a block.
			if (block != 0 && (desc.width % 4 != 0 || desc.height % 4 != 0))
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": its size is {}x{}, each side must be a multiple of 4 for a compressed format", desc.name, desc.width, desc.height);
				return false;
			}

			const std::uint32_t maxLevels = maxTextureLevels(desc.width, desc.height);
			if (desc.levels.empty() || desc.levels.size() > maxLevels)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": it has {} levels, {}x{} pixels take from 1 to {}", desc.name, desc.levels.size(), desc.width, desc.height, maxLevels);
				return false;
			}

			for (std::size_t level = 0; level < desc.levels.size(); ++level)
			{
				// A row of blocks if it is compressed: one that is only partly used is stored whole.
				const std::uint32_t levelWidth = std::max(1u, desc.width >> level);
				const std::uint32_t rowSize = block != 0 ? (levelWidth + 3) / 4 * block : levelWidth * bytesPerPixel(desc.format);
				const TextureLevel& pixels = desc.levels[level];
				if (pixels.data == nullptr || (pixels.rowPitch != 0 && pixels.rowPitch < rowSize))
				{
					LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": level {} has {}", desc.name, level, pixels.data == nullptr ? "no data" : "a rowPitch smaller than a row");
					return false;
				}
			}
			return true;
		}

		bool isValidRenderTarget(const TextureDesc& desc)
		{
			if (desc.format != Format::RGBA16Float && desc.format != Format::RG16Float && desc.format != Format::RGBA8Unorm && desc.format != Format::RGBA8UnormSrgb
				&& desc.format != Format::BGRA8UnormSrgb)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the format of a render target must be RGBA16Float, RG16Float, RGBA8Unorm, RGBA8UnormSrgb or BGRA8UnormSrgb", desc.name);
				return false;
			}

			if (!desc.levels.empty())
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": a render target takes no levels, it is drawn into", desc.name);
				return false;
			}
			return true;
		}

		bool isValidStorage(const TextureDesc& desc)
		{
			// Not RGBA8UnormSrgb: D3D12 cannot write it from a compute shader.
			if (desc.format != Format::RGBA8Unorm && desc.format != Format::RGBA16Float && desc.format != Format::R32Float && desc.format != Format::R32Uint)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": the format of a storage texture must be RGBA8Unorm, RGBA16Float, R32Float or R32Uint", desc.name);
				return false;
			}

			if (!desc.levels.empty())
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": a storage texture takes no levels but a levelCount, compute shaders write it", desc.name);
				return false;
			}

			const std::uint32_t maxLevels = maxTextureLevels(desc.width, desc.height);
			if (desc.levelCount == 0 || desc.levelCount > maxLevels)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": its levelCount is {}, {}x{} pixels take from 1 to {}", desc.name, desc.levelCount, desc.width, desc.height, maxLevels);
				return false;
			}
			return true;
		}
	}

	bool isValid(const TextureDesc& desc)
	{
		if (desc.width == 0 || desc.height == 0 || desc.width > kMaxTextureSize || desc.height > kMaxTextureSize)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": its size is {}x{}, each side must be from 1 to {}", desc.name, desc.width, desc.height, kMaxTextureSize);
			return false;
		}

		if (desc.isCube && (desc.usage != TextureUsage::Storage || desc.width != desc.height))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": a cube must be a storage texture with square faces, not {}x{}", desc.name, desc.width, desc.height);
			return false;
		}

		switch (desc.usage)
		{
		case TextureUsage::DepthTarget:		return isValidDepthTarget(desc);
		case TextureUsage::Sampled:			return isValidSampled(desc);
		case TextureUsage::RenderTarget:	return isValidRenderTarget(desc);
		case TextureUsage::Storage:			return isValidStorage(desc);
		}
		LATTICE_LOG_ERROR(Renderer, "Could not create texture \"{}\": unknown usage {}", desc.name, static_cast<int>(desc.usage));
		return false;
	}

	bool canRead(TextureHandle texture, Format format, std::uint32_t level, std::uint32_t levelCount)
	{
		if (format != Format::RGBA8Unorm && format != Format::RGBA8UnormSrgb && format != Format::BGRA8UnormSrgb && format != Format::RGBA16Float
			&& format != Format::RG16Float && format != Format::R32Float && format != Format::R32Uint)
		{
			LATTICE_LOG_ERROR(Renderer, "Read of a texture whose format is not RGBA8, BGRA8UnormSrgb, RGBA16Float, RG16Float, R32Float or R32Uint (slot {})", texture.index);
			return false;
		}
		if (level >= levelCount)
		{
			LATTICE_LOG_ERROR(Renderer, "Read of level {} of a texture that has {} (slot {})", level, levelCount, texture.index);
			return false;
		}
		return true;
	}
}
