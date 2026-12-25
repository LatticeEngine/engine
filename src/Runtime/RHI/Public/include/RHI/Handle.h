#pragma once

/// @file
/// Handle: how the engine refers to a GPU resource (ADR-0016, section 2).

#include <cstdint>

namespace lattice::rhi {
	/// A reference to a resource owned by the device: the slot of the resource in its pool, and the
	/// generation of that slot. The generation changes each time the slot is freed, so an old
	/// handle never reaches a new resource that reuses the slot.
	///
	/// Tag only tells the kinds of resources apart: Handle<BufferTag> and Handle<TextureTag> are
	/// different types, and one cannot be passed where the other is expected. It is never defined.
	///
	/// Generation 0 means "no resource": Handle{} is the null handle, never valid.
	template<typename Tag>
	struct Handle {
		std::uint32_t index{ 0 };	///< slot of the resource in its pool
		std::uint32_t generation{ 0 };	///< generation of that slot; 0 is the null handle

		/// True for the null handle. A non-null handle may still be stale: only the device knows.
		[[nodiscard]] constexpr bool isNull() const noexcept { return generation == 0; }

		/// Same slot and same generation.
		[[nodiscard]] constexpr bool operator==(const Handle& handle) const noexcept
		{
			return index == handle.index && generation == handle.generation;
		}
	};

	struct BufferTag;	///< tag of BufferHandle
	struct TextureTag;	///< tag of TextureHandle
	struct PipelineTag;	///< tag of PipelineHandle
	struct ComputePipelineTag;	///< tag of ComputePipelineHandle
	struct ReadbackTag;	///< tag of ReadbackHandle
	struct SamplerTag;	///< tag of SamplerHandle

	using BufferHandle = Handle<BufferTag>;		///< a vertex, index or storage buffer
	using TextureHandle = Handle<TextureTag>;	///< a texture or a render target
	using PipelineHandle = Handle<PipelineTag>;	///< a pipeline state: shaders and fixed states
	using ComputePipelineHandle = Handle<ComputePipelineTag>;	///< a compute shader, ready to run (ADR-0022)
	using ReadbackHandle = Handle<ReadbackTag>;	///< a copy of a texture the CPU will read (ADR-0020)
	using SamplerHandle = Handle<SamplerTag>;	///< how a texture is read (ADR-0020)
}
