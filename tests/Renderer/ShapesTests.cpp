#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "Geometry/AABB.h"
#include "Math/Vector.h"
#include "Renderer/Mesh.h"
#include "Renderer/Shapes.h"

// ADR-0021, step 4: the simple shapes and the box of a mesh. No GPU is needed.

namespace {
	using lattice::geometry::AABB;
	using lattice::math::Vec2;
	using lattice::math::Vec3;
	using lattice::renderer::MeshData;
	using lattice::renderer::Vertex;
	using lattice::renderer::computeBounds;
	using lattice::renderer::makeCube;
	using lattice::renderer::makePlane;
	using lattice::renderer::makeSphere;

	struct Shape {
		std::string name;
		MeshData data;
		bool isClosed;
	};

	std::vector<Shape> shapes()
	{
		return {
			{ "cube", makeCube(), true },
			{ "large cube", makeCube(10.0f), true },
			{ "sphere", makeSphere(), true },
			{ "smallest sphere", makeSphere(2.0f, 3, 2), true },
			{ "odd sphere", makeSphere(1.0f, 7, 5), true },
			{ "plane", makePlane(), false },
			{ "long plane", makePlane(8.0f, 2.0f), false },
		};
	}

	// The side a triangle shows: towards whoever sees its vertices go clockwise.
	Vec3 facing(const Vertex& a, const Vertex& b, const Vertex& c)
	{
		return (b.position - a.position).crossProduct(c.position - a.position);
	}

	void expectNear(const Vec3& actual, const Vec3& expected, float epsilon, const std::string& what)
	{
		EXPECT_NEAR(actual.x, expected.x, epsilon) << what;
		EXPECT_NEAR(actual.y, expected.y, epsilon) << what;
		EXPECT_NEAR(actual.z, expected.z, epsilon) << what;
	}
}

// --- Every shape ---

TEST(RendererShapes, IndicesAreTrianglesOfExistingVertices)
{
	for (const Shape& shape : shapes()) {
		ASSERT_FALSE(shape.data.indices.empty()) << shape.name;
		EXPECT_EQ(shape.data.indices.size() % 3, 0u) << shape.name;
		std::vector<bool> isUsed(shape.data.vertices.size(), false);
		for (const std::uint32_t index : shape.data.indices) {
			ASSERT_LT(index, shape.data.vertices.size()) << shape.name;
			isUsed[index] = true;
		}
		// The only spare vertices are the last one of the row of each pole of a sphere.
		EXPECT_LE(std::count(isUsed.begin(), isUsed.end(), false), 2) << shape.name;
	}
}

TEST(RendererShapes, NormalsHaveALengthOfOne)
{
	for (const Shape& shape : shapes())
		for (const Vertex& vertex : shape.data.vertices)
			EXPECT_NEAR(vertex.normal.length(), 1.0f, 1e-5f) << shape.name;
}

TEST(RendererShapes, TrianglesShowTheSideOfTheirNormals)
{
	// Clockwise from outside, or culling would hide them. None is flat: its area is not 0.
	for (const Shape& shape : shapes()) {
		const std::vector<std::uint32_t>& indices = shape.data.indices;
		for (std::size_t i = 0; i < indices.size(); i += 3) {
			const Vertex& a = shape.data.vertices[indices[i]];
			const Vertex& b = shape.data.vertices[indices[i + 1]];
			const Vertex& c = shape.data.vertices[indices[i + 2]];
			const Vec3 side = facing(a, b, c);
			EXPECT_GT(side.length(), 1e-6f) << shape.name << ", triangle " << i / 3;
			EXPECT_GT(side.dotProduct(a.normal + b.normal + c.normal), 0.0f) << shape.name << ", triangle " << i / 3;
		}
	}
}

TEST(RendererShapes, ClosedShapesHaveNormalsPointingOutwards)
{
	for (const Shape& shape : shapes())
		if (shape.isClosed)
			for (const Vertex& vertex : shape.data.vertices)
				EXPECT_GT(vertex.normal.dotProduct(vertex.position), 0.0f) << shape.name;	// centred on the origin
}

TEST(RendererShapes, ClosedShapesHaveNoHole)
{
	// Each edge is shared by two triangles that go along it in opposite directions. Compared by exact
	// position: vertices at the same place with other normals are the same corner.
	using Point = std::tuple<float, float, float>;
	const auto point = [](const Vertex& v) {
		return Point(v.position.x + 0.0f, v.position.y + 0.0f, v.position.z + 0.0f);	// -0 becomes 0
	};
	for (const Shape& shape : shapes()) {
		if (!shape.isClosed)
			continue;
		std::map<std::pair<Point, Point>, int> edges;
		const std::vector<std::uint32_t>& indices = shape.data.indices;
		for (std::size_t i = 0; i < indices.size(); i += 3)
			for (std::size_t side = 0; side < 3; ++side)
				++edges[{ point(shape.data.vertices[indices[i + side]]), point(shape.data.vertices[indices[i + (side + 1) % 3]]) }];
		for (const auto& [edge, count] : edges) {
			EXPECT_EQ(count, 1) << shape.name;
			EXPECT_TRUE(edges.contains({ edge.second, edge.first })) << shape.name;
		}
	}
}

TEST(RendererShapes, TheImageStaysInsideItsBorders)
{
	for (const Shape& shape : shapes()) {
		Vec2 low(1.0f, 1.0f);
		Vec2 high(0.0f, 0.0f);
		for (const Vertex& vertex : shape.data.vertices) {
			low = Vec2(std::min(low.x, vertex.uv.x), std::min(low.y, vertex.uv.y));
			high = Vec2(std::max(high.x, vertex.uv.x), std::max(high.y, vertex.uv.y));
		}
		EXPECT_EQ(low, Vec2(0.0f, 0.0f)) << shape.name;	// the whole image, and no more
		EXPECT_EQ(high, Vec2(1.0f, 1.0f)) << shape.name;
	}
}

TEST(RendererShapes, TheImageIsNeverMirrored)
{
	// Seen from outside, u goes right and v goes down: in the image too, triangles go clockwise.
	for (const Shape& shape : shapes()) {
		const std::vector<std::uint32_t>& indices = shape.data.indices;
		for (std::size_t i = 0; i < indices.size(); i += 3) {
			const Vec2 a = shape.data.vertices[indices[i]].uv;
			const Vec2 ab = shape.data.vertices[indices[i + 1]].uv - a;
			const Vec2 ac = shape.data.vertices[indices[i + 2]].uv - a;
			EXPECT_GT(ab.x * ac.y - ab.y * ac.x, 0.0f) << shape.name << ", triangle " << i / 3;
		}
	}
}

// --- Each shape ---

TEST(RendererShapes, TangentsAreOnTheSurface)
{
	for (const Shape& shape : shapes()) {
		for (const Vertex& vertex : shape.data.vertices) {
			const Vec3 tangent(vertex.tangent.x, vertex.tangent.y, vertex.tangent.z);
			EXPECT_NEAR(tangent.length(), 1.0f, 1e-5f) << shape.name;
			EXPECT_NEAR(tangent.dotProduct(vertex.normal), 0.0f, 1e-5f) << shape.name;
			EXPECT_EQ(std::abs(vertex.tangent.w), 1.0f) << shape.name;
		}
	}
}

TEST(RendererShapes, TangentsFollowTheImage)
{
	// The directions of the image on each triangle, from its places and its coordinates (ADR-0026, section 4).
	for (const Shape& shape : shapes()) {
		const bool isCurved = shape.name.find("sphere") != std::string::npos;
		for (std::size_t i = 0; i < shape.data.indices.size(); i += 3) {
			std::array<Vertex, 3> corners;
			for (std::size_t corner = 0; corner < 3; ++corner)
				corners[corner] = shape.data.vertices[shape.data.indices[i + corner]];
			const Vec3 edge1 = corners[1].position - corners[0].position;
			const Vec3 edge2 = corners[2].position - corners[0].position;
			const Vec2 uv1 = corners[1].uv - corners[0].uv;
			const Vec2 uv2 = corners[2].uv - corners[0].uv;
			const float area = uv1.x * uv2.y - uv2.x * uv1.y;
			ASSERT_NE(area, 0.0f) << shape.name;
			const Vec3 right = ((edge1 * uv2.y - edge2 * uv1.y) / area).normalisedCopy();
			const Vec3 top = ((edge1 * uv2.x - edge2 * uv1.x) / area).normalisedCopy();	// v goes down
			for (const Vertex& vertex : corners) {
				const Vec3 tangent(vertex.tangent.x, vertex.tangent.y, vertex.tangent.z);
				const Vec3 third = vertex.normal.crossProduct(tangent) * vertex.tangent.w;
				// Exactly the same on a flat face; on a sphere, the triangle is only near the surface.
				EXPECT_GT(tangent.dotProduct(right), isCurved ? 0.1f : 0.9999f) << shape.name << ", triangle " << i / 3;
				EXPECT_GT(third.dotProduct(top), isCurved ? 0.1f : 0.9999f) << shape.name << ", triangle " << i / 3;
			}
		}
	}
}

TEST(RendererShapes, CubeHasSixFacesOfFourVertices)
{
	const MeshData cube = makeCube();
	EXPECT_EQ(cube.vertices.size(), 24u);
	EXPECT_EQ(cube.indices.size(), 36u);
	std::map<std::tuple<float, float, float>, int> faces;
	for (const Vertex& vertex : cube.vertices)
		++faces[{ vertex.normal.x, vertex.normal.y, vertex.normal.z }];
	EXPECT_EQ(faces.size(), 6u);
	for (const auto& [normal, count] : faces)
		EXPECT_EQ(count, 4);
}

TEST(RendererShapes, CubeShowsTheImageUprightOnItsSides)
{
	for (const Vertex& vertex : makeCube().vertices)
		if (vertex.normal.y == 0.0f)
			EXPECT_EQ(vertex.uv.y, vertex.position.y > 0.0f ? 0.0f : 1.0f);
}

TEST(RendererShapes, SphereVerticesAreAtItsRadius)
{
	for (const Vertex& vertex : makeSphere(3.0f, 20, 10).vertices) {
		EXPECT_NEAR(vertex.position.length(), 3.0f, 1e-5f);
		expectNear(vertex.position, vertex.normal * 3.0f, 1e-5f, "normal");
	}
}

TEST(RendererShapes, SphereHasTheSegmentsAndRingsAskedFor)
{
	const MeshData sphere = makeSphere(1.0f, 8, 4);
	EXPECT_EQ(sphere.vertices.size(), 9u * 5u);
	EXPECT_EQ(sphere.indices.size(), 3u * 8u * (2u * 4u - 2u));	// one triangle, not two, against the poles
}

TEST(RendererShapes, SphereShowsTheMiddleOfTheImageAtTheFront)
{
	const MeshData sphere = makeSphere(1.0f, 8, 4);
	const auto at = [&](const Vec2& uv) {
		const auto it = std::find_if(sphere.vertices.begin(), sphere.vertices.end(), [&](const Vertex& v) { return v.uv == uv; });
		return it == sphere.vertices.end() ? Vec3(9.0f, 9.0f, 9.0f) : it->position;
	};
	expectNear(at(Vec2(0.5f, 0.5f)), Vec3(0.0f, 0.0f, -1.0f), 1e-6f, "middle");
	expectNear(at(Vec2(0.75f, 0.5f)), Vec3(1.0f, 0.0f, 0.0f), 1e-6f, "right");
	expectNear(at(Vec2(0.0f, 0.5f)), Vec3(0.0f, 0.0f, 1.0f), 1e-6f, "left end");
	EXPECT_EQ(at(Vec2(1.0f, 0.5f)), at(Vec2(0.0f, 0.5f)));
	EXPECT_EQ(at(Vec2(0.0f, 0.0f)), Vec3(0.0f, 1.0f, 0.0f));
}

TEST(RendererShapes, PlaneFacesUp)
{
	const MeshData plane = makePlane(8.0f, 2.0f);
	EXPECT_EQ(plane.vertices.size(), 4u);
	EXPECT_EQ(plane.indices.size(), 6u);
	for (const Vertex& vertex : plane.vertices) {
		EXPECT_EQ(vertex.normal, Vec3(0.0f, 1.0f, 0.0f));
		EXPECT_EQ(vertex.position.y, 0.0f);
		EXPECT_EQ(vertex.uv.y, vertex.position.z > 0.0f ? 0.0f : 1.0f);	// the top of the image is far away
	}
}

// --- Boxes ---

TEST(RendererMeshBounds, OfEachShape)
{
	const auto expectBox = [](const MeshData& data, const Vec3& half, const std::string& what) {
		const AABB box = computeBounds(data);
		expectNear(box.min, -half, 1e-6f, what);
		expectNear(box.max, half, 1e-6f, what);
	};
	expectBox(makeCube(), Vec3(0.5f, 0.5f, 0.5f), "cube");
	expectBox(makeCube(4.0f), Vec3(2.0f, 2.0f, 2.0f), "large cube");
	expectBox(makeSphere(), Vec3(0.5f, 0.5f, 0.5f), "sphere");
	expectBox(makePlane(8.0f, 2.0f), Vec3(4.0f, 0.0f, 1.0f), "plane");	// flat, not empty
}

TEST(RendererMeshBounds, OfAnyVertices)
{
	MeshData data;
	EXPECT_TRUE(computeBounds(data).isEmpty());
	data.vertices = { { Vec3(1.0f, 2.0f, 3.0f), {}, {} } };
	EXPECT_EQ(computeBounds(data).min, Vec3(1.0f, 2.0f, 3.0f));
	EXPECT_EQ(computeBounds(data).max, Vec3(1.0f, 2.0f, 3.0f));
	data.vertices.push_back({ Vec3(-4.0f, 5.0f, 3.0f), {}, {} });
	EXPECT_EQ(computeBounds(data).min, Vec3(-4.0f, 2.0f, 3.0f));
	EXPECT_EQ(computeBounds(data).max, Vec3(1.0f, 5.0f, 3.0f));
}
