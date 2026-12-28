#pragma once

/// @file
/// fillBuffer: new content for a storage buffer of the renderer, with the barriers around it (ADR-0027, section 1).

#include <cstdint>

#include "RHI/CommandList.h"

namespace lattice::renderer {
	/// Writes the start of buffer, a storage buffer in the ShaderRead state: the one they are created in, and
	/// the one the renderer leaves its buffers in between two frames.
	/// @param size How many bytes of data to copy.
	/// @param next The state buffer is in after that: ShaderWrite if a shader completes it.
	inline void fillBuffer(rhi::CommandList& commandList, rhi::BufferHandle buffer, const void* data, std::uint32_t size,
		rhi::ResourceState next = rhi::ResourceState::ShaderRead)
	{
		commandList.barrier(buffer, rhi::ResourceState::ShaderRead, rhi::ResourceState::CopyDest);
		commandList.updateBuffer(buffer, 0, data, size);
		commandList.barrier(buffer, rhi::ResourceState::CopyDest, next);
	}
}
