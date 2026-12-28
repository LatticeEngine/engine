#include "Renderer/Shapes.h"

#include <cmath>
#include <numbers>

#include "LatticeAssert.h"

namespace lattice::renderer {
	namespace {
		using math::Vec2;
		using math::Vec3;
		using math::Vec4;

		/// The w of every tangent: no shape shows the image mirrored, and cross(normal, tangent) then goes down in it.
		constexpr float kTangentSide = -1.0f;

		/// Two triangles for the corners a, b, c, d, given clockwise.
		void addQuad(MeshData& data, std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d)
		{
			data.indices.insert(data.indices.end(), { a, b, c, a, c, d });
		}

		/// A rectangle around center, with its own four vertices. right and up go from the center to the
		/// right and top edges, as seen by someone facing it.
		void addFace(MeshData& data, const Vec3& center, const Vec3& right, const Vec3& up, const Vec3& normal)
		{
			const std::uint32_t first = static_cast<std::uint32_t>(data.vertices.size());
			const Vec4 tangent(right.normalisedCopy(), kTangentSide);
			data.vertices.push_back({ center - right + up, normal, Vec2(0.0f, 0.0f), tangent });
			data.vertices.push_back({ center + right + up, normal, Vec2(1.0f, 0.0f), tangent });
			data.vertices.push_back({ center + right - up, normal, Vec2(1.0f, 1.0f), tangent });
			data.vertices.push_back({ center - right - up, normal, Vec2(0.0f, 1.0f), tangent });
			addQuad(data, first, first + 1, first + 2, first + 3);
		}
	}

	MeshData makeCube(float size)
	{
		LATTICE_ASSERT(size > 0.0f, Renderer, "makeCube: the size must be positive");
		const float half = size * 0.5f;
		const Vec3 x(half, 0.0f, 0.0f);
		const Vec3 y(0.0f, half, 0.0f);
		const Vec3 z(0.0f, 0.0f, half);

		// 4 vertices per face, not 8 for the cube: a corner has one normal on each of its 3 faces.
		MeshData data;
		data.vertices.reserve(24);
		data.indices.reserve(36);
		addFace(data, -z,  x,  y, Vec3( 0.0f,  0.0f, -1.0f));	// front
		addFace(data,  z, -x,  y, Vec3( 0.0f,  0.0f,  1.0f));	// back
		addFace(data,  x,  z,  y, Vec3( 1.0f,  0.0f,  0.0f));	// right
		addFace(data, -x, -z,  y, Vec3(-1.0f,  0.0f,  0.0f));	// left
		addFace(data,  y,  x,  z, Vec3( 0.0f,  1.0f,  0.0f));	// top
		addFace(data, -y,  x, -z, Vec3( 0.0f, -1.0f,  0.0f));	// bottom
		return data;
	}

	MeshData makeSphere(float radius, std::uint32_t segments, std::uint32_t rings)
	{
		LATTICE_ASSERT(radius > 0.0f, Renderer, "makeSphere: the radius must be positive");
		LATTICE_ASSERT(segments >= 3 && rings >= 2, Renderer, "makeSphere: at least 3 segments and 2 rings");
		constexpr float pi = std::numbers::pi_v<float>;

		// A grid of vertices wrapped around the sphere. Its first and last columns are at the same
		// place, with the two ends of the image; its first and last rows are the poles.
		const std::uint32_t columns = segments + 1;
		MeshData data;
		data.vertices.reserve(static_cast<std::size_t>(columns) * (rings + 1));
		data.indices.reserve(static_cast<std::size_t>(segments) * (rings - 1) * 6);
		for (std::uint32_t row = 0; row <= rings; ++row) {
			const float v = static_cast<float>(row) / static_cast<float>(rings);
			const bool isPole = row == 0 || row == rings;
			const float y = row == 0 ? 1.0f : row == rings ? -1.0f : std::cos(pi * v);
			const float distance = isPole ? 0.0f : std::sin(pi * v);	// to the y axis; sin(pi) is not exactly 0
			for (std::uint32_t column = 0; column < columns; ++column) {
				const float u = static_cast<float>(column) / static_cast<float>(segments);
				// The last column takes the angle of the first: exactly the same place, no gap.
				const float angle = 2.0f * pi * static_cast<float>(column % segments) / static_cast<float>(segments);
				const Vec3 normal(-std::sin(angle) * distance, y, std::cos(angle) * distance);
				// Where the vertices go when angle grows. Without distance: a pole has one per column too.
				const Vec4 tangent(-std::cos(angle), 0.0f, -std::sin(angle), kTangentSide);
				data.vertices.push_back({ normal * radius, normal, Vec2(u, v), tangent });
			}
		}

		for (std::uint32_t row = 0; row < rings; ++row) {
			for (std::uint32_t column = 0; column < segments; ++column) {
				const std::uint32_t topLeft = row * columns + column;
				const std::uint32_t bottomLeft = topLeft + columns;
				// Against a pole, one side of the rectangle is a point: one triangle is enough.
				if (row == 0)
					data.indices.insert(data.indices.end(), { topLeft, bottomLeft + 1, bottomLeft });
				else if (row == rings - 1)
					data.indices.insert(data.indices.end(), { topLeft, topLeft + 1, bottomLeft });
				else
					addQuad(data, topLeft, topLeft + 1, bottomLeft + 1, bottomLeft);
			}
		}
		return data;
	}

	MeshData makePlane(float width, float depth)
	{
		LATTICE_ASSERT(width > 0.0f && depth > 0.0f, Renderer, "makePlane: the width and the depth must be positive");
		MeshData data;
		addFace(data, Vec3(0.0f, 0.0f, 0.0f), Vec3(width * 0.5f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, depth * 0.5f), Vec3(0.0f, 1.0f, 0.0f));
		return data;
	}
}
