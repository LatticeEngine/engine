#pragma once

/// @file
/// Meshes: the triangles of an object, in CPU memory (MeshData) then on the GPU (Mesh)
/// (ADR-0021, section 2).

#include <cstdint>
#include <memory>
#include <vector>

#include "Geometry/AABB.h"
#include "Math/Vector.h"
#include "RHI/Handle.h"

namespace lattice::renderer {
	/// One vertex of a mesh, as it is laid out in the vertex buffer.
	struct Vertex {
		math::Vec3 position;	///< in the object's own space, in metres, y up
		math::Vec3 normal;		///< the direction the surface faces, of length 1
		math::Vec2 uv;			///< where in the image: (0, 0) is its top left corner, (1, 1) its bottom right one
		/// What a normal map leans along (ADR-0026, section 4): in xyz the direction of the right of the
		/// image on the surface, of length 1. The one of its top is cross(normal, tangent) * w, where w is 1
		/// or -1: some meshes show the image mirrored. All 0 if there is none: the shaders then find both
		/// from the neighbouring pixels.
		math::Vec4 tangent;
	};
	static_assert(sizeof(Vertex) == 48, "the vertex shaders read 12 floats with nothing between them");

	/// The triangles of a mesh, in CPU memory. Three indices make a triangle; its vertices go clockwise
	/// seen from the side to draw (ADR-0019, section 5).
	struct MeshData {
		std::vector<Vertex> vertices;
		std::vector<std::uint32_t> indices;	///< positions in vertices
	};

	/// The smallest box that contains every vertex; AABB::EMPTY without vertices.
	[[nodiscard]] geometry::AABB computeBounds(const MeshData& data) noexcept;

	/// What is left of a mesh in CPU memory, for Renderer::raycast.
	struct MeshTriangles {
		std::vector<math::Vec3> positions;
		std::vector<std::uint32_t> indices;	///< positions in positions, three per triangle
	};

	/// A mesh on the GPU, owned by the Renderer: made by Renderer::createMesh, read with
	/// Renderer::mesh.
	struct Mesh {
		rhi::BufferHandle vertices;		///< of Vertex; shared with other meshes (ADR-0024, section 2)
		rhi::BufferHandle indices;		///< of 32 bits; shared as well. They count from firstVertex
		std::uint32_t firstVertex{ 0 };	///< where this mesh starts in vertices: the baseVertex of drawIndexed
		std::uint32_t vertexCount{ 0 };
		std::uint32_t firstIndex{ 0 };	///< where this mesh starts in indices
		std::uint32_t indexCount{ 0 };	///< three per triangle
		geometry::AABB bounds;			///< in the object's own space
		float radius{ 0.0f };			///< of the sphere around the centre of bounds that contains every vertex
		std::shared_ptr<const MeshTriangles> triangles;	///< null without RendererDesc::keepsTriangles
	};

	struct MeshTag;	///< tag of MeshHandle

	/// A reference to a mesh of the Renderer: a slot and a generation, like the handles of the RHI. Many
	/// objects can share one mesh.
	using MeshHandle = rhi::Handle<MeshTag>;
}
