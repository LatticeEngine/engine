#pragma once

/// @file
/// Buffers: blocks of GPU memory the shaders read, described by a BufferDesc and created by
/// Device::createBuffer (ADR-0016, section 2).

#include <cstdint>
#include <string_view>

namespace lattice::rhi {
	/// What a buffer is for. It decides how the backend creates it and where it can be bound.
	enum class BufferUsage : std::uint8_t {
		Vertex = 0,		///< vertices, read by the input assembler (CommandList::setVertexBuffer)
		Index = 1		///< indices of vertices, 2 or 4 bytes each (CommandList::setIndexBuffer)
	};

	/// Everything needed to create a buffer.
	struct BufferDesc {
		BufferUsage usage{BufferUsage::Vertex};
		std::uint64_t size{0};				///< in bytes; must not be 0
		/// Size of one element in bytes: one vertex for a vertex buffer. For an index buffer, it gives
		/// the type of the indices: 2 for uint16, 4 for uint32, anything else is an error (ADR-0019).
		std::uint32_t stride{0};
		const void* initialData{nullptr};	///< size bytes copied into the buffer at creation; nullptr: left uninitialised
		std::string_view name;				///< shown by PIX and RenderDoc (ADR-0016, section 7); optional
	};
}
