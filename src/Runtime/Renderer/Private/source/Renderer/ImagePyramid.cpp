#include "Renderer/ImagePyramid.h"

#include <algorithm>
#include <optional>

#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Pipeline.h"
#include "RHI/Sampler.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"

namespace lattice::renderer {
	namespace {
		// cbuffer Settings of LatticeImageHalf.cs.hlsl, which only reads the size, and of LatticeImageBlur.cs.hlsl.
		struct Constants {
			std::uint32_t width;
			std::uint32_t height;
			std::uint32_t sourceWidth;
			std::uint32_t sourceHeight;
			std::uint32_t sourceLevel;
			std::uint32_t isVertical;
			std::uint32_t padding[2];
		};
		static_assert(sizeof(Constants) == 32);

		constexpr std::uint32_t half(std::uint32_t size) { return std::max(1u, size / 2); }

		rhi::ComputePipelineHandle createPipeline(rhi::Device& device, const char* shaderName)
		{
			const std::optional<rhi::ShaderBytecode> shader = rhi::loadShader(device.backend(), shaderName, rhi::ShaderStage::Compute);
			if (!shader)
				return {};
			rhi::ComputePipelineDesc desc;
			desc.computeShader = &*shader;
			desc.name = shaderName;
			return device.createComputePipeline(desc);
		}

		void dispatch(rhi::CommandList& commandList, const Constants& constants)
		{
			commandList.setConstants(0, constants);
			commandList.dispatch((constants.width + 7) / 8, (constants.height + 7) / 8);	// groups of 8 x 8 pixels
		}
	}

	std::unique_ptr<ImagePyramid> ImagePyramid::create(rhi::Device& device)
	{
		// Not std::make_unique: it cannot reach the private constructor.
		std::unique_ptr<ImagePyramid> pyramid(new ImagePyramid(device));
		pyramid->_halfPipeline = createPipeline(device, "LatticeImageHalf");
		pyramid->_blurPipeline = createPipeline(device, "LatticeImageBlur");
		rhi::SamplerDesc sampler;
		sampler.addressU = rhi::AddressMode::Clamp;
		sampler.addressV = rhi::AddressMode::Clamp;
		pyramid->_sampler = device.createSampler(sampler);
		if (pyramid->_halfPipeline.isNull() || pyramid->_blurPipeline.isNull() || pyramid->_sampler.isNull())
			return nullptr;
		return pyramid;
	}

	ImagePyramid::~ImagePyramid()
	{
		_device.destroy(_texture);
		_device.destroy(_blurred);
		_device.destroy(_halfPipeline);
		_device.destroy(_blurPipeline);
	}

	bool ImagePyramid::resize(std::uint32_t width, std::uint32_t height)
	{
		if (width != _imageWidth || height != _imageHeight) {
			_device.destroy(_texture);	// once no frame uses them
			_device.destroy(_blurred);
			_blurred = {};
			_isFilled = false;
			_imageWidth = width;
			_imageHeight = height;

			rhi::TextureDesc desc;
			desc.usage = rhi::TextureUsage::Storage;
			desc.format = rhi::Format::RGBA16Float;
			desc.width = half(width);
			desc.height = half(height);
			_levelCount = std::min(kMaxLevels, rhi::maxTextureLevels(desc.width, desc.height));
			desc.levelCount = _levelCount;
			desc.name = "Image pyramid";
			_texture = _device.createTexture(desc);
			if (_levelCount > 1) {
				// Large enough for the second level, before its height is divided by two.
				desc.width = half(desc.width);
				desc.levelCount = 1;
				desc.name = "Image pyramid, half blurred";
				_blurred = _device.createTexture(desc);
			}
		}
		return !_texture.isNull() && (_levelCount == 1 || !_blurred.isNull());
	}

	void ImagePyramid::update(rhi::CommandList& commandList, rhi::TextureHandle image)
	{
		using enum rhi::ResourceState;
		_isFilled = true;
		std::uint32_t width = half(_imageWidth);
		std::uint32_t height = half(_imageHeight);
		commandList.barrier(_texture, ShaderRead, ShaderWrite);
		commandList.setComputePipeline(_halfPipeline);
		commandList.setTexture(0, image);
		commandList.setSampler(0, _sampler);
		commandList.setStorageTexture(0, _texture);
		dispatch(commandList, { width, height });
		commandList.barrier(_texture, ShaderWrite, ShaderRead);

		// From left to right, then from top to bottom: 12 reads for each pixel instead of 36. It also takes a second
		// texture, which is needed anyway: a shader cannot read a level while it writes another one.
		commandList.setComputePipeline(_blurPipeline);
		for (std::uint32_t level = 1; level < _levelCount; ++level) {
			commandList.barrier(_blurred, ShaderRead, ShaderWrite);
			commandList.setTexture(0, _texture);
			commandList.setStorageTexture(0, _blurred);
			dispatch(commandList, { half(width), height, width, height, level - 1, 0 });
			commandList.barrier(_blurred, ShaderWrite, ShaderRead);

			commandList.barrier(_texture, ShaderRead, ShaderWrite);
			commandList.setTexture(0, _blurred);
			commandList.setStorageTexture(0, _texture, level);
			dispatch(commandList, { half(width), half(height), half(width), height, 0, 1 });
			commandList.barrier(_texture, ShaderWrite, ShaderRead);
			width = half(width);
			height = half(height);
		}
	}
}
