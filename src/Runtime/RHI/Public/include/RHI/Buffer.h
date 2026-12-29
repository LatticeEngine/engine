#pragma once

/// @file
/// Buffers: blocks of GPU memory the shaders read, described by a BufferDesc and created by
/// Device::createBuffer (ADR-0016, section 2).

#include <cstdint>
#include <string_view>

#include "RHI/Handle.h"

namespace lattice::rhi {
	/// What a buffer is for. It decides how the backend creates it and where it can be bound.
	enum class BufferUsage : std::uint8_t {
		Vertex = 0,		///< vertices, read by the input assembler (CommandList::setVertexBuffer)
		Index = 1,		///< indices of vertices, 2 or 4 bytes each (CommandList::setIndexBuffer)
		/// An array of structs or of numbers, read by the shaders and written by compute shaders. The CPU
		/// writes it with CommandList::updateBuffer and reads it with CommandList::readBuffer (ADR-0022,
		/// section 2).
		Storage = 2
	};

	/// The largest element of a storage buffer, in bytes: the limit of D3D12.
	inline constexpr std::uint32_t kMaxStorageStride = 2048;

	/// Everything needed to create a buffer.
	struct BufferDesc {
		BufferUsage usage{BufferUsage::Vertex};
		std::uint64_t size{0};				///< in bytes; must not be 0
		/// Size of one element in bytes: one vertex for a vertex buffer. For an index buffer, it gives
		/// the type of the indices: 2 for uint16, 4 for uint32, anything else is an error (ADR-0019).
		/// For a storage buffer, it is the size of the HLSL struct: a multiple of 4, at most
		/// kMaxStorageStride, and size is a multiple of it.
		std::uint32_t stride{0};
		const void* initialData{nullptr};	///< size bytes copied into the buffer at creation; nullptr: left uninitialised
		std::string_view name;				///< shown by PIX and RenderDoc (ADR-0016, section 7); optional
	};

	/// Whether a buffer can be created from desc: the rules above, the same for all the backends, and at most 4 GB. Logs
	/// what is wrong. For the backends.
	[[nodiscard]] bool isValid(const BufferDesc& desc);
	/// Whether Device::writeBuffer can write size bytes from offset in this buffer, created with this usage and this size.
	/// Logs what is wrong. For the backends.
	[[nodiscard]] bool canWrite(BufferHandle buffer, BufferUsage usage, std::uint64_t bufferSize, std::uint64_t offset, std::uint64_t size);
	/// Whether a command can copy size bytes from offset, to or from this buffer, which must be a storage buffer. Logs what
	/// is wrong. For the backends.
	/// @param verb What the command does, for the log: "Update".
	[[nodiscard]] bool canCopyPart(BufferHandle buffer, BufferUsage usage, std::uint64_t bufferSize, std::uint32_t offset, std::uint64_t size,
		std::string_view verb);
}
