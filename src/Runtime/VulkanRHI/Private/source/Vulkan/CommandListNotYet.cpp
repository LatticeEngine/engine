#include <string_view>

#include "Logging/Logger.h"
#include "Vulkan/CommandList.h"

// The commands that the Vulkan backend does not have yet. The RHI asks for all of them: each one is here until the step of
// ADR-0027, section 12, that writes it.

namespace lattice::vulkan {
	namespace {
		void notYet(std::string_view what)
		{
			LATTICE_LOG_ERROR(Renderer, "The Vulkan command list has no {} yet", what);
		}
	}

	void CommandList::clearDepth(rhi::TextureHandle)
	{
		notYet("clearDepth");
	}

	void CommandList::setTexture(std::uint32_t, rhi::TextureHandle)
	{
		notYet("setTexture");
	}

	void CommandList::setBuffer(std::uint32_t, rhi::BufferHandle)
	{
		notYet("setBuffer");
	}

	void CommandList::setStorageBuffer(std::uint32_t, rhi::BufferHandle)
	{
		notYet("setStorageBuffer");
	}

	void CommandList::setSampler(std::uint32_t, rhi::SamplerHandle)
	{
		notYet("setSampler");
	}

	void CommandList::drawIndexedIndirect(rhi::BufferHandle, std::uint32_t, std::uint32_t, rhi::BufferHandle, std::uint32_t)
	{
		notYet("drawIndexedIndirect");
	}

	void CommandList::setStorageTexture(std::uint32_t, rhi::TextureHandle, std::uint32_t)
	{
		notYet("setStorageTexture");
	}

	void CommandList::setComputePipeline(rhi::ComputePipelineHandle)
	{
		notYet("setComputePipeline");
	}

	void CommandList::dispatch(std::uint32_t, std::uint32_t, std::uint32_t)
	{
		notYet("dispatch");
	}

	void CommandList::dispatchIndirect(rhi::BufferHandle, std::uint32_t)
	{
		notYet("dispatchIndirect");
	}

	rhi::ReadbackHandle CommandList::readTexture(rhi::TextureHandle, std::uint32_t)
	{
		notYet("readTexture");
		return {};
	}
}
