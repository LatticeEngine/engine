#pragma once

/// @file
/// CommandList: the commands the CPU records for the GPU, then submits in one go (ADR-0016,
/// section 1).

#include <cstdint>
#include <type_traits>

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

	/// How clip space maps to the pixels of the render target: x, y in [-1, 1] become the
	/// rectangle (x, y, width, height), in pixels from the top-left corner; depth in [0, 1] becomes
	/// [minDepth, maxDepth]. (0, 0, width, height) fills the whole target.
	struct Viewport {
		float x{0.0f};
		float y{0.0f};
		float width{0.0f};
		float height{0.0f};
		float minDepth{0.0f};
		float maxDepth{1.0f};
	};

	/// A rectangle of pixels, from the top-left corner.
	struct Rect {
		std::int32_t x{0};
		std::int32_t y{0};
		std::uint32_t width{0};
		std::uint32_t height{0};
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

		// Drawing: set the target, the viewport, the scissor, the pipeline and the vertices, then
		// draw. They stay set for the following draws, until begin() forgets them.

		/// The following draws draw into target. It must be in the RenderTarget state.
		virtual void setRenderTarget(TextureHandle target) = 0;
		/// The following draws map clip space to viewport.
		virtual void setViewport(const Viewport& viewport) = 0;
		/// The following draws only write the pixels inside rect. There is no default: without
		/// it, nothing is drawn.
		virtual void setScissor(const Rect& rect) = 0;
		/// The following draws use pipeline: its shaders, vertex layout, fixed states, topology.
		virtual void setPipeline(PipelineHandle pipeline) = 0;
		/// The following draws read their vertices from buffer, a vertex buffer.
		virtual void setVertexBuffer(BufferHandle buffer) = 0;
		/// Copies size bytes from data at once, and binds them to constant buffer slot slot (the
		/// HLSL cbuffer at register(b<slot>)) for the following draws (ADR-0018, section 2). data
		/// can be reused right after the call. The binding stays across setPipeline. Slots go from
		/// 0 to kMaxConstantBufferSlots - 1; a constant buffer is at most 64 KiB.
		virtual void setConstants(std::uint32_t slot, const void* data, std::uint32_t size) = 0;
		/// setConstants(slot, &value, sizeof(T)): value's layout must match the HLSL cbuffer,
		/// which packs its members into 16-byte vectors.
		template<typename T>
		void setConstants(std::uint32_t slot, const T& value)
		{
			static_assert(std::is_trivially_copyable_v<T>, "constants are copied as bytes");
			setConstants(slot, &value, static_cast<std::uint32_t>(sizeof(T)));
		}
		/// Draws vertexCount vertices of the vertex buffer, from firstVertex: 3 for one triangle.
		/// The default argument is here only: an override that repeated it could give another one.
		virtual void draw(std::uint32_t vertexCount, std::uint32_t firstVertex = 0) = 0;
	protected:
		/// Only backends construct a command list.
		CommandList() = default;
	};
}
