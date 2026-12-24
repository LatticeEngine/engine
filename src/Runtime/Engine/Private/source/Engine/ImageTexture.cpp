#include "Engine/ImageTexture.h"

#include <vector>

#include "RHI/Format.h"
#include "RHI/Texture.h"

namespace lattice::engine {
	rhi::TextureHandle createTexture(rhi::Device& device, const image::Image& image, std::string_view name)
	{
		// Views of the pixels of image: the device copies them.
		std::vector<rhi::TextureLevel> levels;
		levels.reserve(image.levels.size());
		for (const std::vector<std::byte>& pixels : image.levels)
			levels.push_back({ pixels.data() });

		rhi::TextureDesc desc;
		desc.usage = rhi::TextureUsage::Sampled;
		desc.format = image.colorSpace == image::ColorSpace::Srgb ? rhi::Format::RGBA8UnormSrgb : rhi::Format::RGBA8Unorm;
		desc.width = image.width;
		desc.height = image.height;
		desc.levels = levels;
		desc.name = name;
		return device.createTexture(desc);
	}
}
