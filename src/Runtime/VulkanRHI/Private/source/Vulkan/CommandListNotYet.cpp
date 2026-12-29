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

	void CommandList::barrier(rhi::BufferHandle, rhi::ResourceState, rhi::ResourceState)
	{
		notYet("barrier");
	}

	void CommandList::clearDepth(rhi::TextureHandle)
	{
		notYet("clearDepth");
	}

	void CommandList::setRenderTarget(rhi::TextureHandle, rhi::TextureHandle)
	{
		notYet("setRenderTarget");
	}

	void CommandList::setViewport(const rhi::Viewport&)
	{
		notYet("setViewport");
	}

	void CommandList::setScissor(const rhi::Rect&)
	{
		notYet("setScissor");
	}

	void CommandList::setPipeline(rhi::PipelineHandle)
	{
		notYet("setPipeline");
	}

	void CommandList::setVertexBuffer(rhi::BufferHandle)
	{
		notYet("setVertexBuffer");
	}

	void CommandList::setIndexBuffer(rhi::BufferHandle)
	{
		notYet("setIndexBuffer");
	}

	void CommandList::setInstanceBuffer(rhi::BufferHandle)
	{
		notYet("setInstanceBuffer");
	}

	void CommandList::setConstants(std::uint32_t, const void*, std::uint32_t)
	{
		notYet("setConstants");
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

	void CommandList::draw(std::uint32_t, std::uint32_t)
	{
		notYet("draw");
	}

	void CommandList::drawIndexed(std::uint32_t, std::uint32_t, std::int32_t, std::uint32_t, std::uint32_t)
	{
		notYet("drawIndexed");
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

	void CommandList::updateBuffer(rhi::BufferHandle, std::uint32_t, const void*, std::uint32_t)
	{
		notYet("updateBuffer");
	}

	rhi::ReadbackHandle CommandList::readBuffer(rhi::BufferHandle, std::uint32_t, std::uint32_t)
	{
		notYet("readBuffer");
		return {};
	}
}
