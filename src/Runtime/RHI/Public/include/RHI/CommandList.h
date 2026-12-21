#pragma once

/// @file
/// CommandList: the commands the CPU records for the GPU, then submits in one go (ADR-0016,
/// section 1).

#include <cstdint>

#include "Math/Vector.h"
#include "RHI/Handle.h"

namespace lattice::rhi {
	/// What a resource is being used for. A barrier moves it from one state to another; the GPU
	/// finishes the old use before starting the new one (ADR-0016, section 1).
	enum class ResourceState : std::uint8_t {
		Present = 0,		///< shown on screen, or ready to be: a back buffer outside the frame
		RenderTarget = 1,	///< drawn into
		Common = 2			///< no particular use
	};

	/// Commands recorded by the CPU between begin() and end(), then submitted to the GPU by the
	/// device. Each backend derives from it; the engine only holds a CommandList.
	///
	/// It owns backend objects (the D3D12 command list and allocators), so it cannot be copied.
	/// Only a backend can construct one.
	class CommandList {
	public:
		/// Releases the backend's objects. Virtual: a backend's command list is destroyed through
		/// a CommandList.
		virtual ~CommandList() = default;

		CommandList(const CommandList&) = delete;
		CommandList& operator=(const CommandList&) = delete;

		/// Starts recording, once per frame. Forgets the commands of the last recording.
		virtual void begin() = 0;
		/// Stops recording. The list can then be submitted to the device.
		virtual void end() = 0;

		/// Records that texture moves from state before to state after.
		virtual void barrier(TextureHandle texture, ResourceState before, ResourceState after) = 0;
		/// Records the clearing of target to color: x, y, z, w are red, green, blue, alpha, each
		/// from 0 to 1. target must be in the RenderTarget state.
		virtual void clearRenderTarget(TextureHandle target, const math::Vec4& color) = 0;
	protected:
		/// Only backends construct a command list.
		CommandList() = default;
	};
}
