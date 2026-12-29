#pragma once

/// @file
/// What a rhi::ReadbackHandle stands for in the Vulkan backend (ADR-0020, section 5).

#include <cstdint>

#include "RHI/Handle.h"
#include "RHI/Pool.h"
#include "Vulkan/Buffer.h"

namespace lattice::vulkan {
	/// A copy on its way to the program: the GPU writes it, the program reads it.
	struct Readback {
		Buffer buffer;				///< in memory of MemoryUse::Readback; its size is that of the copy
		rhi::Format format{ rhi::Format::Unknown };	///< of the pixels, in rows with nothing between them; Unknown: the bytes of a buffer
		std::uint32_t width{ 0 };	///< in pixels
		std::uint32_t height{ 0 };	///< in pixels
		std::uint64_t frame{ 0 };	///< the copy is done once the GPU has finished this frame; 0: its list is not submitted yet
		bool destroyed{ false };	///< destroy() was called: only waits to be released
	};

	/// The readbacks of a device, found by their handle.
	using Readbacks = rhi::Pool<rhi::ReadbackTag, Readback>;
}
