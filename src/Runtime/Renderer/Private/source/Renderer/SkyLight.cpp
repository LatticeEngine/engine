#include "Renderer/SkyLight.h"

#include <array>
#include <optional>

#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Pipeline.h"
#include "RHI/Sampler.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"

namespace lattice::renderer {
	namespace {
		// cbuffer Settings of LatticeSkyCube.cs.hlsl and LatticeSkyBlur.cs.hlsl.
		struct Constants {
			math::Vec3 toSun;
			float height;
			float roughness;
			std::uint32_t size;			// of a face at this level
			std::uint32_t sampleCount;	// for each pixel
			float padding;
		};
		static_assert(sizeof(Constants) == 32);

		// A smaller level is rougher: each pixel needs more of the sky, but there are fewer of them. The first one is the
		// sky itself.
		constexpr std::array<std::uint32_t, SkyLight::kCubeLevels> kSampleCounts{ 0, 64, 128, 256, 1024, 1024 };

		rhi::TextureHandle createImage(rhi::Device& device, std::uint32_t width, std::uint32_t height, const char* name, std::uint32_t cubeLevels = 0)
		{
			rhi::TextureDesc desc;
			desc.usage = rhi::TextureUsage::Storage;
			desc.format = rhi::Format::RGBA16Float;
			desc.width = width;
			desc.height = height;
			desc.isCube = cubeLevels > 0;
			desc.levelCount = desc.isCube ? cubeLevels : 1;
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

	std::unique_ptr<SkyLight> SkyLight::create(rhi::Device& device)
	{
		// Not std::make_unique: it cannot reach the private constructor.
		std::unique_ptr<SkyLight> light(new SkyLight(device));
		light->_cube = createImage(device, kCubeSize, kCubeSize, "Sky cube", kCubeLevels);
		light->_copies = createImage(device, kCubeSize, kCubeSize, "Sky copies", kCopyLevels);
		light->_colors = createImage(device, kColorCount, 1, "Sky colours");
		light->_table = createImage(device, kTableSize, kTableSize, "Reflection table");
		light->_cubePipeline = createPipeline(device, "LatticeSkyCube");
		light->_blurPipeline = createPipeline(device, "LatticeSkyBlur");
		light->_colorsPipeline = createPipeline(device, "LatticeSkyColors");
		light->_tablePipeline = createPipeline(device, "LatticeReflectionTable");
		rhi::SamplerDesc sampler;
		sampler.addressU = rhi::AddressMode::Clamp;
		sampler.addressV = rhi::AddressMode::Clamp;
		light->_sampler = device.createSampler(sampler);

		if (light->_cube.isNull() || light->_copies.isNull() || light->_colors.isNull() || light->_table.isNull() || light->_sampler.isNull()
			|| light->_cubePipeline.isNull() || light->_blurPipeline.isNull() || light->_colorsPipeline.isNull() || light->_tablePipeline.isNull())
			return nullptr;
		return light;
	}

	SkyLight::~SkyLight()
	{
		_device.destroy(_cube);
		_device.destroy(_copies);
		_device.destroy(_colors);
		_device.destroy(_table);
		_device.destroy(_cubePipeline);
		_device.destroy(_blurPipeline);
		_device.destroy(_colorsPipeline);
		_device.destroy(_tablePipeline);
	}

	void SkyLight::prepareTable(rhi::CommandList& commandList)
	{
		if (_hasTable)
			return;
		commandList.barrier(_table, rhi::ResourceState::ShaderRead, rhi::ResourceState::ShaderWrite);
		commandList.setComputePipeline(_tablePipeline);
		commandList.setStorageTexture(0, _table);
		commandList.dispatch(kTableSize / 8, kTableSize / 8);	// groups of 8 x 8 pixels
		commandList.barrier(_table, rhi::ResourceState::ShaderWrite, rhi::ResourceState::ShaderRead);
		_hasTable = true;
	}

	bool SkyLight::update(rhi::CommandList& commandList, rhi::TextureHandle view, bool isNewView, const math::Vec3& toSun, float height)
	{
		if (_isFilled && !isNewView && toSun == _toSun)
			return false;

		prepareTable(commandList);
		_isFilled = true;
		_toSun = toSun;

		Constants constants{ toSun, height, 0.0f, 0, 0, 0.0f };
		commandList.setTexture(0, view);
		commandList.setSampler(0, _sampler);

		commandList.barrier(_cube, rhi::ResourceState::ShaderRead, rhi::ResourceState::ShaderWrite);
		commandList.barrier(_copies, rhi::ResourceState::ShaderRead, rhi::ResourceState::ShaderWrite);
		commandList.setComputePipeline(_cubePipeline);
		commandList.setConstants(0, constants);
		commandList.setStorageTexture(0, _cube);
		for (std::uint32_t level = 0; level < kCopyLevels; ++level)
			commandList.setStorageTexture(1 + level, _copies, level);
		commandList.dispatch(kCubeSize / 8, kCubeSize / 8, 6);
		commandList.barrier(_copies, rhi::ResourceState::ShaderWrite, rhi::ResourceState::ShaderRead);

		commandList.setComputePipeline(_blurPipeline);
		commandList.setTexture(0, _copies);
		for (std::uint32_t level = 1; level < kCubeLevels; ++level) {
			constants.roughness = static_cast<float>(level) / static_cast<float>(kCubeLevels - 1);
			constants.size = kCubeSize >> level;
			constants.sampleCount = kSampleCounts[level];
			commandList.setConstants(0, constants);
			commandList.setStorageTexture(0, _cube, level);
			commandList.dispatch((constants.size + 7) / 8, (constants.size + 7) / 8, 6);
		}
		commandList.barrier(_cube, rhi::ResourceState::ShaderWrite, rhi::ResourceState::ShaderRead);

		commandList.barrier(_colors, rhi::ResourceState::ShaderRead, rhi::ResourceState::ShaderWrite);
		commandList.setComputePipeline(_colorsPipeline);
		commandList.setStorageTexture(0, _colors);
		commandList.dispatch(1);	// one group does them all
		commandList.barrier(_colors, rhi::ResourceState::ShaderWrite, rhi::ResourceState::ShaderRead);
		return true;
	}
}
