#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include "AssetTool/ModelConverter.h"
#include "Renderer/Shapes.h"

// ADR-0026, sections 3 and 4: from the model of a file to the motif of the engine.

namespace {
	using lattice::asset::MotifData;
	using lattice::asset::MotifNode;
	using lattice::asset::kNoIndex;
	using lattice::assettool::ConvertOptions;
	using lattice::assettool::Report;
	using lattice::assettool::SourceModel;
	using lattice::assettool::SourceNode;
	using lattice::assettool::SourcePart;
	using lattice::assettool::convertModel;
	using lattice::math::Mat3;
	using lattice::math::Mat4;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::MeshData;
	using lattice::renderer::Vertex;

	Vec3 mirrored(const Vec3& v) { return Vec3(-v.x, v.y, v.z); }
	Vec3 directionOf(const Vec4& tangent) { return Vec3(tangent.x, tangent.y, tangent.z); }

	void expectNear(const Vec3& actual, const Vec3& expected, float epsilon = 1e-5f)
	{
		EXPECT_NEAR(actual.x, expected.x, epsilon);
		EXPECT_NEAR(actual.y, expected.y, epsilon);
		EXPECT_NEAR(actual.z, expected.z, epsilon);
	}

	// A mesh of the engine as a file would hold it: the conversion must give it back.
	SourcePart toSource(MeshData mesh)
	{
		for (Vertex& vertex : mesh.vertices) {
			vertex.position = mirrored(vertex.position);
			vertex.normal = mirrored(vertex.normal);
			vertex.tangent = Vec4(-vertex.tangent.x, vertex.tangent.y, vertex.tangent.z, -vertex.tangent.w);
		}
		for (std::size_t i = 0; i < mesh.indices.size(); i += 3)
			std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
		return { std::move(mesh), true, true, true };
	}

	SourceModel modelOf(SourcePart part)
	{
		SourceModel model;
		model.meshes.push_back({ "Mesh", { std::move(part) } });
		model.nodes.push_back({ .name = "Node", .mesh = 0 });
		return model;
	}

	MotifData convert(const SourceModel& model, float scale = 1.0f)
	{
		Report report;
		std::optional<MotifData> motif = convertModel(model, ConvertOptions{ scale }, report);
		EXPECT_TRUE(motif.has_value()) << report.error;
		return motif ? std::move(*motif) : MotifData{};
	}

	const Vertex& corner(const MeshData& mesh, std::size_t i) { return mesh.vertices[mesh.indices[i]]; }

	// Same triangles in the same order, whatever the way their vertices are shared.
	void expectSameTriangles(const MeshData& actual, const MeshData& expected, float tangentEpsilon = 1e-4f)
	{
		ASSERT_EQ(actual.indices.size(), expected.indices.size());
		for (std::size_t i = 0; i < expected.indices.size(); ++i) {
			SCOPED_TRACE(testing::Message() << "corner " << i);
			// A corner can change place inside its triangle, not the way round.
			const std::size_t first = i - i % 3;
			std::size_t same = first;
			while (same < first + 3 && (corner(actual, same).position - corner(expected, first).position).length() > 1e-5f)
				++same;
			ASSERT_LT(same, first + 3);
			const Vertex& a = corner(actual, first + (same - first + i % 3) % 3);
			const Vertex& b = corner(expected, i);
			expectNear(a.position, b.position);
			expectNear(a.normal, b.normal);
			EXPECT_EQ(a.uv, b.uv);
			expectNear(directionOf(a.tangent), directionOf(b.tangent), tangentEpsilon);
			EXPECT_EQ(a.tangent.w, b.tangent.w);
		}
	}

	Mat4 localMatrix(const MotifNode& node)
	{
		const auto column = [&node](const Vec3& axis) { const Vec3 v = node.rotation * axis; return Vec4(v.x, v.y, v.z, 0.0f); };
		return Mat4::fromColumns(column(Vec3(node.scale.x, 0.0f, 0.0f)), column(Vec3(0.0f, node.scale.y, 0.0f)), column(Vec3(0.0f, 0.0f, node.scale.z)),
			Vec4(node.position.x, node.position.y, node.position.z, 1.0f));
	}

	// Where the vertices of every node are in the world, node by node.
	std::vector<std::vector<Vec3>> worldCorners(const MotifData& motif)
	{
		std::vector<Mat4> worlds;
		std::vector<std::vector<Vec3>> corners;
		for (const MotifNode& node : motif.nodes) {
			worlds.push_back(node.parent == kNoIndex ? localMatrix(node) : worlds[node.parent] * localMatrix(node));
			corners.emplace_back();
			if (node.mesh != kNoIndex)
				for (const auto& [part, material] : motif.meshes[node.mesh].parts)
					for (std::size_t i = 0; i < part.indices.size(); ++i)
						corners.back().push_back(worlds.back().transformPoint(corner(part, i).position));
		}
		return corners;
	}

	// The normal of each triangle, from its corners, points where its vertices say.
	void expectFacesOutwards(const MeshData& mesh)
	{
		for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
			const Vec3 across = (corner(mesh, i + 1).position - corner(mesh, i).position).crossProduct(corner(mesh, i + 2).position - corner(mesh, i).position);
			for (std::size_t j = 0; j < 3; ++j)
				EXPECT_GT(across.normalisedCopy().dotProduct(corner(mesh, i + j).normal), 0.5f) << "triangle " << i / 3;
		}
	}

	// A skew: no position, rotation and scale can make it.
	const Mat3 kSkew = Mat3::fromColumns(Vec3(1.0f, 0.0f, 0.0f), Vec3(0.5f, 1.0f, 0.0f), Vec3(0.0f, 0.25f, 2.0f));
}

// --- Meshes ---

TEST(ModelConverter, ATriangleIsMirroredWithoutChangingWhatIsSeen)
{
	// In front of the viewer of a glTF file, who looks towards -z: the image is upright.
	SourcePart part;
	part.triangles.vertices = { { Vec3(1.0f, 2.0f, 3.0f), {}, { 0.0f, 1.0f }, {} }, { Vec3(3.0f, 2.0f, 3.0f), {}, { 1.0f, 1.0f }, {} },
		{ Vec3(1.0f, 5.0f, 3.0f), {}, { 0.0f, 0.0f }, {} } };
	part.triangles.indices = { 0, 1, 2 };
	part.hasUvs = true;
	const MotifData motif = convert(modelOf(part));
	ASSERT_EQ(motif.meshes.size(), 1u);
	const MeshData& mesh = motif.meshes[0].parts.at(0).triangles;
	ASSERT_EQ(mesh.indices.size(), 3u);
	expectNear(corner(mesh, 0).position, Vec3(-1.0f, 2.0f, 3.0f));
	expectNear(corner(mesh, 1).position, Vec3(-1.0f, 5.0f, 3.0f));	// the last two changed places
	expectNear(corner(mesh, 2).position, Vec3(-3.0f, 2.0f, 3.0f));
	for (const Vertex& vertex : mesh.vertices) {
		expectNear(vertex.normal, Vec3(0.0f, 0.0f, 1.0f));
		expectNear(directionOf(vertex.tangent), Vec3(-1.0f, 0.0f, 0.0f));	// the right of the image
		expectNear(vertex.normal.crossProduct(directionOf(vertex.tangent)) * vertex.tangent.w, Vec3(0.0f, 1.0f, 0.0f));	// its top
	}
	expectFacesOutwards(mesh);
}

TEST(ModelConverter, TheShapesOfTheEngineComeBackTheSame)
{
	for (const MeshData& shape : { lattice::renderer::makeCube(2.0f), lattice::renderer::makePlane(3.0f, 2.0f), lattice::renderer::makeSphere(1.0f) }) {
		const MotifData motif = convert(modelOf(toSource(shape)));
		ASSERT_EQ(motif.meshes.size(), 1u);
		const MeshData& mesh = motif.meshes[0].parts.at(0).triangles;
		expectSameTriangles(mesh, shape);
		EXPECT_LE(mesh.vertices.size(), shape.vertices.size());
	}
}

TEST(ModelConverter, MissingNormalsAndTangentsAreComputed)
{
	// Of a cube, whose normals are flat: exactly the ones that were removed.
	const MeshData cube = lattice::renderer::makeCube(2.0f);
	SourcePart part = toSource(cube);
	part.hasTangents = false;
	expectSameTriangles(convert(modelOf(part)).meshes.at(0).parts.at(0).triangles, cube);
	part.hasNormals = false;
	for (Vertex& vertex : part.triangles.vertices)
		vertex.normal = Vec3(9.0f, 9.0f, 9.0f);	// not to be read
	const MotifData motif = convert(modelOf(part));
	expectSameTriangles(motif.meshes.at(0).parts.at(0).triangles, cube);
	EXPECT_EQ(motif.meshes[0].parts[0].triangles.vertices.size(), 24u);	// four per face again

	// Without coordinates, there is no image to follow.
	part.hasUvs = false;
	for (const Vertex& vertex : convert(modelOf(part)).meshes.at(0).parts.at(0).triangles.vertices)
		EXPECT_EQ(vertex.tangent, Vec4(0.0f, 0.0f, 0.0f, 0.0f));
}

TEST(ModelConverter, TheTangentsOfTheFileAreKept)
{
	SourcePart part = toSource(lattice::renderer::makePlane(1.0f, 1.0f));
	for (Vertex& vertex : part.triangles.vertices)
		vertex.tangent = Vec4(0.0f, 0.0f, 2.0f, 1.0f);	// not the ones of its image, and too long
	for (const Vertex& vertex : convert(modelOf(part)).meshes.at(0).parts.at(0).triangles.vertices)
		EXPECT_EQ(vertex.tangent, Vec4(0.0f, 0.0f, 1.0f, -1.0f));
	// Along the normal, a shader could not use it.
	for (Vertex& vertex : part.triangles.vertices)
		vertex.tangent = Vec4(0.0f, 1.0f, 0.0f, 1.0f);
	for (const Vertex& vertex : convert(modelOf(part)).meshes.at(0).parts.at(0).triangles.vertices)
		EXPECT_EQ(vertex.tangent, Vec4(0.0f, 0.0f, 0.0f, 0.0f));
}

TEST(ModelConverter, CoordinatesThatAreAllTheSameGiveNoBrokenTangent)
{
	SourcePart part = toSource(lattice::renderer::makeCube(1.0f));
	part.hasTangents = false;
	for (Vertex& vertex : part.triangles.vertices)
		vertex.uv = { 0.5f, 0.5f };
	for (const Vertex& vertex : convert(modelOf(part)).meshes.at(0).parts.at(0).triangles.vertices) {
		const Vec3 tangent = directionOf(vertex.tangent);
		if (tangent.length() != 0.0f)
			EXPECT_NEAR(vertex.normal.crossProduct(tangent).length(), 1.0f, 1e-3f);
	}
}

TEST(ModelConverter, SharedCornersAreMergedAndFlatTrianglesRemoved)
{
	SourcePart part;
	part.hasNormals = true;
	const Vec3 up(0.0f, 0.0f, 1.0f);
	// A square whose two triangles share nothing, with a -0 in one of them.
	part.triangles.vertices = { { Vec3(0.0f, 0.0f, 0.0f), up, {}, {} }, { Vec3(1.0f, 0.0f, 0.0f), up, {}, {} }, { Vec3(1.0f, 1.0f, 0.0f), up, {}, {} },
		{ Vec3(0.0f, 0.0f, -0.0f), up, {}, {} }, { Vec3(1.0f, 1.0f, 0.0f), up, {}, {} }, { Vec3(0.0f, 1.0f, 0.0f), up, {}, {} } };
	part.triangles.indices = { 0, 1, 2, 3, 4, 5, 0, 0, 1, 0, 2, 4 };	// the last two are a line
	const MeshData mesh = convert(modelOf(part)).meshes.at(0).parts.at(0).triangles;
	EXPECT_EQ(mesh.vertices.size(), 4u);
	EXPECT_EQ(mesh.indices.size(), 6u);
}

TEST(ModelConverter, AWrongNormalBecomesTheOneOfItsTriangle)
{
	SourcePart part = toSource(lattice::renderer::makeCube(2.0f));
	part.triangles.vertices[0].normal = Vec3(0.0f, 0.0f, 0.0f);
	part.triangles.vertices[1].normal = Vec3(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f);
	part.triangles.vertices[2].normal = part.triangles.vertices[2].normal * 5.0f;
	expectSameTriangles(convert(modelOf(part)).meshes.at(0).parts.at(0).triangles, lattice::renderer::makeCube(2.0f));
}

TEST(ModelConverter, OnlyTheMeshesThatAreShownAreKeptAndOnlyOnce)
{
	const SourcePart cube = toSource(lattice::renderer::makeCube(1.0f));
	SourceModel model;
	model.meshes = { { "Unused", { cube } }, { "Wheel", { cube, SourcePart{}, cube } }, { "Empty", { SourcePart{} } } };
	model.nodes = { { .name = "Left", .mesh = 1 }, { .name = "Right", .mesh = 1 }, { .name = "Nothing", .mesh = 2 }, { .name = "Group" } };
	const MotifData motif = convert(model);
	ASSERT_EQ(motif.meshes.size(), 1u);
	EXPECT_EQ(motif.meshes[0].name, "Wheel");
	EXPECT_EQ(motif.meshes[0].parts.size(), 2u);
	ASSERT_EQ(motif.nodes.size(), 4u);
	EXPECT_EQ(motif.nodes[0].mesh, 0u);
	EXPECT_EQ(motif.nodes[1].mesh, 0u);
	EXPECT_EQ(motif.nodes[2].mesh, kNoIndex);
	EXPECT_EQ(motif.nodes[3].mesh, kNoIndex);
}

// --- Transforms ---

TEST(ModelConverter, EveryPointIsWhereTheFileSays)
{
	// A tree with everything: rotations, a scale that is not uniform, a mirror, and a skew in the middle.
	SourceModel model = modelOf(toSource(lattice::renderer::makeCube(1.0f)));
	const Quat turn = Quat::fromAxisAngle(Vec3(1.0f, 2.0f, -0.5f).normalisedCopy(), 0.8f);
	const Quat other = Quat::fromAxisAngle(Vec3(-0.3f, 0.1f, 1.0f).normalisedCopy(), -1.9f);
	model.nodes = {
		{ .name = "Root", .mesh = 0, .position = Vec3(1.0f, -2.0f, 3.0f), .rotation = turn, .scale = Vec3(2.0f, 2.0f, 2.0f) },
		{ .name = "Mirrored", .parent = 0, .mesh = 0, .position = Vec3(4.0f, 0.0f, 1.0f), .rotation = other, .scale = Vec3(-1.0f, 3.0f, 0.5f) },
		{ .name = "Matrix", .parent = 0, .mesh = 0, .position = Vec3(0.0f, 5.0f, 0.0f), .linear = Mat3::fromColumns(turn * Vec3(0.0f, 0.0f, 2.0f), turn * Vec3(3.0f, 0.0f, 0.0f), turn * Vec3(0.0f, -4.0f, 0.0f)) },
		{ .name = "Skewed", .parent = 0, .mesh = 0, .position = Vec3(0.0f, 0.0f, 7.0f), .linear = kSkew },
		{ .name = "Below", .parent = 3, .mesh = 0, .position = Vec3(1.0f, 1.0f, 1.0f), .rotation = other, .scale = Vec3(1.0f, 2.0f, 1.0f) },
		{ .name = "Last", .parent = 4, .mesh = 0, .position = Vec3(-3.0f, 0.0f, 2.0f), .rotation = turn },
	};

	// The same tree with matrices only.
	std::vector<Mat4> worlds;
	for (const SourceNode& node : model.nodes) {
		const auto column = [&node](const Vec3& axis, std::size_t i) {
			const Vec3 v = node.linear ? node.linear->column(i) : node.rotation * axis;
			return Vec4(v.x, v.y, v.z, 0.0f);
		};
		const Mat4 local = Mat4::fromColumns(column(Vec3(node.scale.x, 0.0f, 0.0f), 0), column(Vec3(0.0f, node.scale.y, 0.0f), 1),
			column(Vec3(0.0f, 0.0f, node.scale.z), 2), Vec4(node.position.x, node.position.y, node.position.z, 1.0f));
		worlds.push_back(node.parent == kNoIndex ? local : worlds[node.parent] * local);
	}

	constexpr float kScale = 0.5f;
	const MotifData motif = convert(model, kScale);
	ASSERT_EQ(motif.nodes.size(), model.nodes.size());
	EXPECT_EQ(motif.nodes[0].mesh, motif.nodes[2].mesh);	// a matrix without a skew needs no copy
	EXPECT_NE(motif.nodes[0].mesh, motif.nodes[3].mesh);
	const std::vector<std::vector<Vec3>> corners = worldCorners(motif);
	const MeshData& source = model.meshes[0].parts[0].triangles;
	for (std::size_t n = 0; n < model.nodes.size(); ++n) {
		SCOPED_TRACE(model.nodes[n].name);
		EXPECT_EQ(motif.nodes[n].name, model.nodes[n].name);
		ASSERT_EQ(corners[n].size(), source.indices.size());
		for (std::size_t i = 0; i < source.indices.size(); ++i) {
			const std::size_t swapped = i % 3 == 0 ? i : (i % 3 == 1 ? i + 1 : i - 1);
			expectNear(corners[n][i], mirrored(worlds[n].transformPoint(corner(source, swapped).position)) * kScale, 1e-4f);
		}
	}
	for (const lattice::asset::MotifMesh& mesh : motif.meshes)
		expectFacesOutwards(mesh.parts.at(0).triangles);
}

TEST(ModelConverter, ASkewKeepsTheNormalsAndTheImageRight)
{
	for (const float mirror : { 1.0f, -1.0f }) {
		SCOPED_TRACE(mirror);
		SourceModel model = modelOf(toSource(lattice::renderer::makeCube(1.0f)));
		model.nodes[0].linear = kSkew * Mat3::fromColumns(Vec3(mirror, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));
		const MeshData mesh = convert(model).meshes.at(0).parts.at(0).triangles;
		expectFacesOutwards(mesh);
		for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
			const Vertex& a = corner(mesh, i);
			const Vertex& b = corner(mesh, i + 1);
			const Vertex& c = corner(mesh, i + 2);
			const Vec3 first = b.position - a.position;
			const Vec3 second = c.position - a.position;
			EXPECT_NEAR(a.normal.dotProduct(first), 0.0f, 1e-5f);	// still perpendicular to the surface
			EXPECT_NEAR(a.normal.dotProduct(second), 0.0f, 1e-5f);
			// The directions in which u and v grow, from the corners.
			const float u1 = b.uv.x - a.uv.x, v1 = b.uv.y - a.uv.y, u2 = c.uv.x - a.uv.x, v2 = c.uv.y - a.uv.y;
			const float area = u1 * v2 - u2 * v1;
			const Vec3 right = (first * v2 - second * v1) * (1.0f / area);
			const Vec3 down = (second * u1 - first * u2) * (1.0f / area);
			expectNear(directionOf(a.tangent), right.normalisedCopy(), 1e-4f);
			EXPECT_LT(a.normal.crossProduct(directionOf(a.tangent)).dotProduct(down) * a.tangent.w, 0.0f);
		}
	}
}

TEST(ModelConverter, AScaleOfZeroShowsNothing)
{
	SourceModel model = modelOf(toSource(lattice::renderer::makeCube(1.0f)));
	model.nodes[0].linear = Mat3::fromColumns(Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f));
	Report report;
	const std::optional<MotifData> motif = convertModel(model, {}, report);
	ASSERT_TRUE(motif.has_value());
	EXPECT_EQ(motif->nodes.at(0).mesh, kNoIndex);
	ASSERT_EQ(report.warnings.size(), 1u);
	EXPECT_EQ(report.warnings[0], "it has no triangles to show");
}

TEST(ModelConverter, InfiniteNumbersAreRefused)
{
	const float infinity = std::numeric_limits<float>::infinity();
	SourceModel model = modelOf(toSource(lattice::renderer::makeCube(1.0f)));
	model.meshes[0].parts[0].triangles.vertices[3].position.y = infinity;
	Report report;
	EXPECT_FALSE(convertModel(model, {}, report).has_value());
	EXPECT_NE(report.error.find("mesh \"Mesh\""), std::string::npos) << report.error;

	model = modelOf(toSource(lattice::renderer::makeCube(1.0f)));
	model.nodes[0].scale.z = std::numeric_limits<float>::quiet_NaN();
	EXPECT_FALSE(convertModel(model, {}, report).has_value());
	EXPECT_NE(report.error.find("transform of \"Node\""), std::string::npos) << report.error;
}
