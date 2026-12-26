#include "Renderer/DepthPyramid.h"

#include <algorithm>
#include <optional>

#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Pipeline.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"

namespace lattice::renderer {
	namespace {
		// cbuffer Settings of LatticeDepthReduce.cs.hlsl.
		struct Constants {
			std::uint32_t sourceWidth;
			std::uint32_t sourceHeight;
			std::uint32_t width;
			std::uint32_t height;
		};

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
	}

	std::unique_ptr<DepthPyramid> DepthPyramid::create(rhi::Device& device)
	{
		// Not std::make_unique: it cannot reach the private constructor.
		std::unique_ptr<DepthPyramid> pyramid(new DepthPyramid(device));
		pyramid->_copyPipeline = createPipeline(device, "LatticeDepthCopyLevel");
		pyramid->_reducePipeline = createPipeline(device, "LatticeDepthReduce");
		if (pyramid->_copyPipeline.isNull() || pyramid->_reducePipeline.isNull())
			return nullptr;
		return pyramid;
	}

	DepthPyramid::~DepthPyramid()
	{
		_device.destroy(_texture);
		_device.destroy(_copyPipeline);
		_device.destroy(_reducePipeline);
	}

	bool DepthPyramid::resize(std::uint32_t width, std::uint32_t height)
	{
		if (width == _width && height == _height)
			return !_texture.isNull();

		_device.destroy(_texture);	// once no frame uses it
		_width = width;
		_height = height;
		_levelCount = rhi::maxTextureLevels(width, height);

		rhi::TextureDesc desc;
		desc.usage = rhi::TextureUsage::Storage;
		desc.format = rhi::Format::R32Float;
		desc.width = width;
		desc.height = height;
		desc.levelCount = _levelCount;
		desc.name = "Depth pyramid";
		_texture = _device.createTexture(desc);
		return !_texture.isNull();
	}

	void DepthPyramid::update(rhi::CommandList& commandList, rhi::TextureHandle depth)
	{
		commandList.barrier(_texture, rhi::ResourceState::ShaderRead, rhi::ResourceState::ShaderWrite);
		commandList.setComputePipeline(_copyPipeline);
		commandList.setTexture(0, depth);
		commandList.setStorageTexture(0, _texture);
		commandList.dispatch((_width + 7) / 8, (_height + 7) / 8);	// groups of 8 x 8 pixels

		// Each level reads the one before in the ShaderWrite state: a barrier changes the whole texture.
		commandList.setComputePipeline(_reducePipeline);
		Constants constants{ 0, 0, _width, _height };
		for (std::uint32_t level = 1; level < _levelCount; ++level) {
			constants.sourceWidth = constants.width;
			constants.sourceHeight = constants.height;
			constants.width = std::max(1u, constants.width / 2);
			constants.height = std::max(1u, constants.height / 2);
			commandList.barrier(_texture, rhi::ResourceState::ShaderWrite, rhi::ResourceState::ShaderWrite);
			commandList.setConstants(0, constants);
			commandList.setStorageTexture(0, _texture, level - 1);
			commandList.setStorageTexture(1, _texture, level);
			commandList.dispatch((constants.width + 7) / 8, (constants.height + 7) / 8);
		}
		commandList.barrier(_texture, rhi::ResourceState::ShaderWrite, rhi::ResourceState::ShaderRead);
	}
}
