#include "Vulkan/Device.h"

#include <string_view>

#include "Logging/Logger.h"

// The methods that the Vulkan backend does not have yet. The RHI asks for all of them: each one is here until the step of
// ADR-0027, section 12, that writes it. What gives a result gives the one of a failure.

namespace lattice::vulkan {
	namespace {
		void notYet(std::string_view what)
		{
			LATTICE_LOG_ERROR(Renderer, "The Vulkan backend has no {} yet", what);
		}
	}

	// Step 6.

	rhi::BufferHandle Device::createBuffer(const rhi::BufferDesc&)
	{
		notYet("buffer");
		return {};
	}

	bool Device::writeBuffer(rhi::BufferHandle, std::uint64_t, const void*, std::uint64_t)
	{
		notYet("buffer");
		return false;
	}

	void Device::destroy(rhi::BufferHandle)
	{
	}

	std::optional<rhi::ReadbackData> Device::takeReadback(rhi::ReadbackHandle)
	{
		notYet("readback");
		return std::nullopt;
	}

	void Device::destroy(rhi::ReadbackHandle)
	{
	}

	// Step 7.

	rhi::PipelineHandle Device::createPipeline(const rhi::PipelineDesc&)
	{
		notYet("pipeline");
		return {};
	}

	void Device::destroy(rhi::PipelineHandle)
	{
	}

	// Step 8.

	rhi::TextureHandle Device::createTexture(const rhi::TextureDesc&)
	{
		notYet("texture");
		return {};
	}

	void Device::destroy(rhi::TextureHandle)
	{
	}

	rhi::SamplerHandle Device::createSampler(const rhi::SamplerDesc&)
	{
		notYet("sampler");
		return {};
	}

	const rhi::SamplerDesc* Device::samplerDesc(rhi::SamplerHandle) const
	{
		return nullptr;
	}

	// Step 9.

	rhi::ComputePipelineHandle Device::createComputePipeline(const rhi::ComputePipelineDesc&)
	{
		notYet("compute pipeline");
		return {};
	}

	void Device::destroy(rhi::ComputePipelineHandle)
	{
	}
}
