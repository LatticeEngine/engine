#include "Renderer/AtmosphereImages.h"

#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Pipeline.h"
#include "RHI/Sampler.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"

namespace lattice::renderer {
	namespace {
		// cbuffer Settings of the three shaders.
		struct Constants {
			math::Vec3 groundColor;
			float haze;
			float sunCosine;
			float height;
			float padding[2];
		};
		static_assert(sizeof(Constants) == 32);

		rhi::TextureHandle createImage(rhi::Device& device, std::uint32_t width, std::uint32_t height, const char* name)
		{
			rhi::TextureDesc desc;
			desc.usage = rhi::TextureUsage::Storage;
			desc.format = rhi::Format::RGBA16Float;
			desc.width = width;
			desc.height = height;
			desc.name = name;
			return device.createTexture(desc);
		}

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

	std::unique_ptr<AtmosphereImages> AtmosphereImages::create(rhi::Device& device)
	{
		// Not std::make_unique: it cannot reach the private constructor.
		std::unique_ptr<AtmosphereImages> images(new AtmosphereImages(device));
		images->_transmittance = createImage(device, kTransmittanceWidth, kTransmittanceHeight, "Air transmittance");
		images->_scattered = createImage(device, kScatteredSize, kScatteredSize, "Air scattered light");
		images->_view = createImage(device, kViewWidth, kViewHeight, "Sky view");
		images->_transmittancePipeline = createPipeline(device, "LatticeAirTransmittance");
		images->_scatteredPipeline = createPipeline(device, "LatticeAirScattered");
		images->_viewPipeline = createPipeline(device, "LatticeSkyView");
		rhi::SamplerDesc sampler;
		sampler.addressU = rhi::AddressMode::Clamp;
		sampler.addressV = rhi::AddressMode::Clamp;
		images->_sampler = device.createSampler(sampler);

		if (images->_transmittance.isNull() || images->_scattered.isNull() || images->_view.isNull() || images->_sampler.isNull()
			|| images->_transmittancePipeline.isNull() || images->_scatteredPipeline.isNull() || images->_viewPipeline.isNull())
			return nullptr;
		return images;
	}

	AtmosphereImages::~AtmosphereImages()
	{
		_device.destroy(_transmittance);
		_device.destroy(_scattered);
		_device.destroy(_view);
		_device.destroy(_transmittancePipeline);
		_device.destroy(_scatteredPipeline);
		_device.destroy(_viewPipeline);
	}

	std::uint32_t AtmosphereImages::update(rhi::CommandList& commandList, const AtmosphereState& state)
	{
		if (_computed == state)
			return 0;
		const bool isNewAir = !_computed || _computed->haze != state.haze;
		const bool isNewGround = isNewAir || _computed->groundColor != state.groundColor;
		_computed = state;

		commandList.setConstants(0, Constants{ state.groundColor, state.haze, state.sunCosine, state.height, {} });
		commandList.setSampler(0, _sampler);

		// Each one reads those before it.
		std::uint32_t count = 1;
		if (isNewAir) {
			compute(commandList, _transmittancePipeline, _transmittance, kTransmittanceWidth, kTransmittanceHeight);
			++count;
		}
		commandList.setTexture(0, _transmittance);
		if (isNewGround) {
			compute(commandList, _scatteredPipeline, _scattered, kScatteredSize, kScatteredSize);
			++count;
		}
		commandList.setTexture(1, _scattered);
		compute(commandList, _viewPipeline, _view, kViewWidth, kViewHeight);
		return count;
	}

	void AtmosphereImages::compute(rhi::CommandList& commandList, rhi::ComputePipelineHandle pipeline, rhi::TextureHandle image, std::uint32_t width, std::uint32_t height)
	{
		commandList.barrier(image, rhi::ResourceState::ShaderRead, rhi::ResourceState::ShaderWrite);
		commandList.setComputePipeline(pipeline);
		commandList.setStorageTexture(0, image);
		commandList.dispatch((width + 7) / 8, (height + 7) / 8);	// groups of 8 x 8 pixels
		commandList.barrier(image, rhi::ResourceState::ShaderWrite, rhi::ResourceState::ShaderRead);
	}
}
