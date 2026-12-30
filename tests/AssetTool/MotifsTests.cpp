#include <gtest/gtest.h>

#include <cstddef>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Asset/MotifFile.h"
#include "Platform/Platform.h"

// The models of tests/Motifs, converted by lattice_add_motifs during the build (ADR-0026, section 2).

namespace {
	using lattice::asset::MotifData;
	using lattice::asset::decodeMotifFile;
	using lattice::asset::kNoIndex;
	using lattice::math::Vec3;

	std::optional<MotifData> load(const std::string& name)
	{
		std::ifstream file(lattice::platform::executableDirectory() / "assets" / name, std::ios::binary);
		EXPECT_TRUE(file.is_open()) << name;
		const std::vector<char> bytes{ std::istreambuf_iterator<char>(file), {} };
		return decodeMotifFile(std::as_bytes(std::span(bytes)), name);
	}

	void expectNear(const Vec3& actual, const Vec3& expected)
	{
		EXPECT_NEAR(actual.x, expected.x, 1e-5f);
		EXPECT_NEAR(actual.y, expected.y, 1e-5f);
		EXPECT_NEAR(actual.z, expected.z, 1e-5f);
	}
}

TEST(Motifs, AModelIsConvertedByTheBuild)
{
	const std::optional<MotifData> motif = load("Car.lmotif");
	ASSERT_TRUE(motif.has_value());
	ASSERT_EQ(motif->nodes.size(), 3u);
	EXPECT_EQ(motif->nodes[0].name, "Car");
	EXPECT_EQ(motif->nodes[0].parent, kNoIndex);
	expectNear(motif->nodes[0].position, Vec3(-1.0f, 2.0f, 3.0f));
	EXPECT_EQ(motif->nodes[1].name, "WheelLeft");
	EXPECT_EQ(motif->nodes[1].parent, 0u);
	// A quarter turn that brings x to -z in the file, and so -x to -z in the engine.
	expectNear(motif->nodes[1].rotation * Vec3(-1.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, -1.0f));
	expectNear(motif->nodes[2].scale, Vec3(1.0f, 2.0f, 3.0f));

	ASSERT_EQ(motif->meshes.size(), 1u);
	EXPECT_EQ(motif->meshes[0].name, "Panel");
	ASSERT_EQ(motif->meshes[0].parts.size(), 1u);
	ASSERT_EQ(motif->materials.size(), 1u);
	EXPECT_EQ(motif->meshes[0].parts[0].material, 0u);
	EXPECT_EQ(motif->materials[0].name, "Paint");
	EXPECT_EQ(motif->materials[0].roughness, 0.25f);
	EXPECT_EQ(motif->materials[0].baseColorMap, 0u);
	ASSERT_EQ(motif->textures.size(), 1u);
	EXPECT_EQ(motif->textures[0].name, "Paint.png");
	EXPECT_EQ(motif->textures[0].width, 8u);
	EXPECT_EQ(motif->textures[0].levels.size(), 4u);
	const lattice::renderer::MeshData& panel = motif->meshes[0].parts[0].triangles;
	EXPECT_EQ(panel.vertices.size(), 4u);
	EXPECT_EQ(panel.indices.size(), 6u);
	const lattice::geometry::AABB box = lattice::renderer::computeBounds(panel);
	expectNear(box.min, Vec3(-2.0f, 0.0f, 0.0f));
	expectNear(box.max, Vec3(0.0f, 1.0f, 0.0f));
}

TEST(Motifs, AnFbxFileIsConvertedToMetresAndToItsAxes)
{
	const std::optional<MotifData> motif = load("Sign.lmotif");
	ASSERT_TRUE(motif.has_value());
	ASSERT_EQ(motif->nodes.size(), 1u);
	EXPECT_EQ(motif->nodes[0].name, "Sign");
	expectNear(motif->nodes[0].position, Vec3(-1.0f, 2.0f, 3.0f));
	const lattice::geometry::AABB box = lattice::renderer::computeBounds(motif->meshes.at(0).parts.at(0).triangles);
	expectNear(box.min, Vec3(-2.0f, 0.0f, 0.0f));
	expectNear(box.max, Vec3(0.0f, 1.0f, 0.0f));
	EXPECT_EQ(motif->materials.at(0).name, "Metal");
	EXPECT_EQ(motif->materials[0].baseColor, lattice::math::Vec4(0.25f, 0.5f, 0.75f, 1.0f));
	EXPECT_FLOAT_EQ(motif->materials[0].roughness, 0.25f);
}

TEST(Motifs, AnObjFileIsReadWithItsMaterials)
{
	const std::optional<MotifData> motif = load("Roof.lmotif");
	ASSERT_TRUE(motif.has_value());
	EXPECT_EQ(motif->nodes.at(0).name, "Roof");
	const lattice::geometry::AABB box = lattice::renderer::computeBounds(motif->meshes.at(0).parts.at(0).triangles);
	expectNear(box.min, Vec3(-2.0f, 0.0f, 0.0f));
	expectNear(box.max, Vec3(0.0f, 1.0f, 0.0f));
	EXPECT_EQ(motif->materials.at(0).name, "Tiles");
	EXPECT_EQ(motif->textures.at(motif->materials[0].baseColorMap).name, "Paint.png");
}

TEST(Motifs, TheOptionsOfTheBuildAreApplied)
{
	const std::optional<MotifData> motif = load("Centimetres.lmotif");
	ASSERT_TRUE(motif.has_value());
	expectNear(motif->nodes.at(0).position, Vec3(-1.0f, 0.0f, 0.0f));	// 100 cm
	EXPECT_EQ(motif->nodes[0].scale, Vec3(1.0f, 1.0f, 1.0f));
	expectNear(lattice::renderer::computeBounds(motif->meshes.at(0).parts.at(0).triangles).max, Vec3(0.0f, 0.01f, 0.0f));
	// The second half of a BC5 block is its green, and starts with its value when it is the same everywhere.
	EXPECT_NEAR(std::to_integer<int>(motif->textures.at(motif->materials.at(0).normalMap).levels.at(0).at(8)), 255 - 200, 1);
}
