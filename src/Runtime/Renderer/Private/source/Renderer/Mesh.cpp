#include "Renderer/Mesh.h"

namespace lattice::renderer {
	geometry::AABB computeBounds(const MeshData& data) noexcept
	{
		geometry::AABB bounds;
		for (const Vertex& vertex : data.vertices)
			bounds.merge(vertex.position);
		return bounds;
	}
}
