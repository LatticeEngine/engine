#pragma once

/// @file
/// GeometryBuffers: the vertices and the indices of all the meshes, in a few large buffers
/// (ADR-0024, section 2).

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "RHI/Handle.h"
#include "Renderer/Mesh.h"
#include "Memory/RangeAllocator.h"

namespace lattice::rhi {
	class Device;
}

namespace lattice::renderer {
	/// How much a block holds: 24 MB of vertices and 8 MB of indices.
	struct GeometryBlockSize {
		std::uint32_t vertices{ 524'288 };
		std::uint32_t indices{ 2'097'152 };
	};

	/// The meshes share blocks, each made of a vertex buffer and an index buffer: the GPU can then draw all
	/// the meshes of a block with one indirect call. A block is added when no other has room, and nothing is ever
	/// moved. A mesh larger than a block gets one of its own.
	class GeometryBuffers {
	public:
		/// Creates no block yet. device must outlive it.
		explicit GeometryBuffers(rhi::Device& device, const GeometryBlockSize& blockSize = {});
		/// Destroys the blocks.
		~GeometryBuffers();

		GeometryBuffers(const GeometryBuffers&) = delete;
		GeometryBuffers& operator=(const GeometryBuffers&) = delete;

		/// Copies data, which must have vertices and indices, and fills the members of mesh that say where it is.
		/// false on failure, after logging why: mesh is then unchanged. name is for the log.
		[[nodiscard]] bool add(const MeshData& data, std::string_view name, Mesh& mesh);
		/// The place of mesh is used again once no frame in flight can read it.
		void remove(const Mesh& mesh);

		/// How many blocks there are.
		[[nodiscard]] std::size_t blockCount() const noexcept { return _blocks.size(); }

	private:
		// The place of a mesh in its block.
		struct Place {
			std::uint32_t firstVertex;
			std::uint32_t vertexCount;
			std::uint32_t firstIndex;
			std::uint32_t indexCount;
		};
		// The place of a destroyed mesh, that a frame may still read.
		struct Pending {
			Place place;
			std::uint64_t frame;	// Device::currentFrame() when it was destroyed
		};
		struct Block {
			rhi::BufferHandle vertices;
			rhi::BufferHandle indices;
			memory::RangeAllocator freeVertices;
			memory::RangeAllocator freeIndices;
			std::vector<Pending> pending;	// the oldest first
			std::uint32_t meshCount{ 0 };
			bool isLarge{ false };			// made for one mesh, larger than the others
		};

		// Gives back the places that the GPU no longer reads.
		void releaseCompleted();
		// A place in block, or false if one of its two buffers has no room.
		static bool findPlace(Block& block, Place& place);
		// A new block, at least this large; nullptr on failure, which the device logged.
		Block* createBlock(std::uint32_t vertexCount, std::uint32_t indexCount);
		void destroy(const Block& block);

		rhi::Device& _device;
		GeometryBlockSize _blockSize;
		std::vector<std::unique_ptr<Block>> _blocks;
	};
}
