#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "AssetTool/GltfReader.h"
#include "IO/ByteWriter.h"

// ADR-0026, section 3: glTF files, written by hand for each test.

namespace {
	using lattice::asset::kNoIndex;
	using lattice::assettool::Report;
	using lattice::assettool::SourceModel;
	using lattice::assettool::SourcePart;
	using lattice::assettool::readGltf;
	using lattice::io::ByteWriter;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::math::Vec4;

	// A square in 4 corners, then 6 indices of 16 bits: 60 bytes.
	std::vector<std::byte> squareData(std::uint16_t lastIndex = 3)
	{
		ByteWriter writer;
		for (const float value : { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f })
			writer.writeFloat(value);
		for (const std::uint16_t index : { std::uint16_t{ 0 }, std::uint16_t{ 1 }, std::uint16_t{ 2 }, std::uint16_t{ 0 }, std::uint16_t{ 2 }, lastIndex })
			writer.writeU16(index);
		return writer.take();
	}

	constexpr std::string_view kSquareBuffers = R"("buffers": [{ "uri": "Square.bin", "byteLength": 60 }],
		"bufferViews": [{ "buffer": 0, "byteLength": 48 }, { "buffer": 0, "byteOffset": 48, "byteLength": 12 }],
		"accessors": [{ "bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3" }, { "bufferView": 1, "componentType": 5123, "count": 6, "type": "SCALAR" }])";
	constexpr std::string_view kSquareMesh = R"("meshes": [{ "name": "Square", "primitives": [{ "attributes": { "POSITION": 0 }, "indices": 1 }] }])";

	class GltfReader : public ::testing::Test {
	protected:
		void SetUp() override
		{
			// Letters a Windows path only keeps in UTF-8 or UTF-16, and a space.
			_folder = std::filesystem::path(testing::TempDir()) / std::filesystem::path(u8"lattice gltf \u00e9")
				/ testing::UnitTest::GetInstance()->current_test_info()->name();
			std::filesystem::create_directories(_folder);
		}

		void TearDown() override
		{
			std::error_code ignored;
			std::filesystem::remove_all(_folder, ignored);
		}

		void write(const char* name, std::span<const std::byte> bytes) const
		{
			std::ofstream file(_folder / name, std::ios::binary);
			file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		}

		// Reads a model made of these members of the JSON.
		std::optional<SourceModel> read(std::string_view members)
		{
			const std::string json = std::format(R"({{ "asset": {{ "version": "2.0" }}, {} }})", members);
			write("Model.gltf", std::as_bytes(std::span(json)));
			return readFile("Model.gltf");
		}

		std::optional<SourceModel> readFile(const char* name)
		{
			report = {};
			files.clear();
			std::optional<SourceModel> model = readGltf(_folder / name, files, report);
			EXPECT_EQ(model.has_value(), report.error.empty());
			return model;
		}

		void expectRefused(std::string_view members, std::string_view why)
		{
			EXPECT_FALSE(read(members).has_value());
			EXPECT_NE(report.error.find(why), std::string::npos) << report.error;
		}

		Report report;
		std::vector<std::filesystem::path> files;
	private:
		std::filesystem::path _folder;
	};
}

TEST_F(GltfReader, ReadsAMeshAndSaysWhichFilesItOpened)
{
	write("Square.bin", squareData());
	const std::optional<SourceModel> model = read(std::format(R"("nodes": [{{ "mesh": 0 }}], {}, {})", kSquareMesh, kSquareBuffers));
	ASSERT_TRUE(model.has_value()) << report.error;
	ASSERT_EQ(model->meshes.size(), 1u);
	EXPECT_EQ(model->meshes[0].name, "Square");
	const SourcePart& part = model->meshes[0].parts.at(0);
	ASSERT_EQ(part.triangles.vertices.size(), 4u);
	EXPECT_EQ(part.triangles.vertices[2].position, Vec3(1.0f, 1.0f, 0.0f));
	EXPECT_EQ(part.triangles.indices, (std::vector<std::uint32_t>{ 0, 1, 2, 0, 2, 3 }));
	EXPECT_FALSE(part.hasNormals);
	EXPECT_FALSE(part.hasUvs);
	EXPECT_FALSE(part.hasTangents);
	EXPECT_TRUE(report.warnings.empty());
	ASSERT_EQ(files.size(), 2u);
	EXPECT_EQ(files[0].filename(), "Model.gltf");
	EXPECT_EQ(files[1].filename(), "Square.bin");
	EXPECT_TRUE(std::filesystem::exists(files[1]));
}

TEST_F(GltfReader, ReadsEveryAttributeAndSmallNumbers)
{
	// Per vertex: position (3 floats), normal (3 signed bytes and a hole), uv (2 bytes and a hole), tangent (4 floats).
	ByteWriter writer;
	for (int i = 0; i < 3; ++i) {
		const float x = static_cast<float>(i);
		for (const float value : { x, x + 0.5f, -x })
			writer.writeFloat(value);
		for (const int value : { 0, 127, -127, 0 })
			writer.writeU8(static_cast<std::uint8_t>(value));
		for (const int value : { 255, i * 51, 0, 0 })
			writer.writeU8(static_cast<std::uint8_t>(value));
		for (const float value : { 1.0f, 0.0f, 0.0f, -1.0f })
			writer.writeFloat(value);
	}
	write("Data.bin", writer.take());
	const std::optional<SourceModel> model = read(R"("extensionsUsed": ["KHR_mesh_quantization"], "extensionsRequired": ["KHR_mesh_quantization"],
		"buffers": [{ "uri": "Data.bin", "byteLength": 108 }], "bufferViews": [{ "buffer": 0, "byteLength": 108, "byteStride": 36 }],
		"accessors": [{ "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3" },
			{ "bufferView": 0, "byteOffset": 12, "componentType": 5120, "normalized": true, "count": 3, "type": "VEC3" },
			{ "bufferView": 0, "byteOffset": 16, "componentType": 5121, "normalized": true, "count": 3, "type": "VEC2" },
			{ "bufferView": 0, "byteOffset": 20, "componentType": 5126, "count": 3, "type": "VEC4" }],
		"meshes": [{ "primitives": [{ "attributes": { "POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2, "TANGENT": 3, "TEXCOORD_1": 2 } }] }], "nodes": [{ "mesh": 0 }])");
	ASSERT_TRUE(model.has_value()) << report.error;
	const SourcePart& part = model->meshes.at(0).parts.at(0);
	EXPECT_TRUE(part.hasNormals && part.hasUvs && part.hasTangents);
	EXPECT_EQ(part.triangles.indices, (std::vector<std::uint32_t>{ 0, 1, 2 }));	// none in the file: one after the other
	EXPECT_EQ(part.triangles.vertices[2].position, Vec3(2.0f, 2.5f, -2.0f));
	EXPECT_EQ(part.triangles.vertices[2].normal, Vec3(0.0f, 1.0f, -1.0f));
	EXPECT_FLOAT_EQ(part.triangles.vertices[2].uv.x, 1.0f);
	EXPECT_FLOAT_EQ(part.triangles.vertices[2].uv.y, 0.4f);
	EXPECT_EQ(part.triangles.vertices[2].tangent, Vec4(1.0f, 0.0f, 0.0f, -1.0f));
	EXPECT_EQ(model->nodes.at(0).name, "Mesh 0");	// the file names nothing
	ASSERT_EQ(report.warnings.size(), 1u);
	EXPECT_EQ(report.warnings[0], "its second set of texture coordinates is ignored");
}

TEST_F(GltfReader, StripsAndFansBecomeTriangles)
{
	write("Square.bin", squareData());
	const auto indices = [this](int mode) {
		const std::optional<SourceModel> model = read(std::format(
			R"("nodes": [{{ "mesh": 0 }}], "meshes": [{{ "primitives": [{{ "attributes": {{ "POSITION": 0 }}, "mode": {} }}] }}], {})", mode, kSquareBuffers));
		EXPECT_TRUE(model.has_value()) << report.error;
		return model && !model->meshes.at(0).parts.empty() ? model->meshes[0].parts[0].triangles.indices : std::vector<std::uint32_t>{};
	};
	EXPECT_EQ(indices(5), (std::vector<std::uint32_t>{ 0, 1, 2, 1, 3, 2 }));	// a strip: every other one is turned
	EXPECT_EQ(indices(6), (std::vector<std::uint32_t>{ 0, 1, 2, 0, 2, 3 }));
	EXPECT_TRUE(report.warnings.empty());
	EXPECT_TRUE(indices(1).empty());
	ASSERT_EQ(report.warnings.size(), 1u);
	EXPECT_EQ(report.warnings[0], "its points and lines are ignored");
}

TEST_F(GltfReader, ReadsTheNodesOfItsSceneParentsFirst)
{
	const std::optional<SourceModel> model = read(R"("scene": 1, "scenes": [{ "nodes": [0] }, { "nodes": [3, 4] }], "nodes": [
		{ "name": "Elsewhere" },
		{ "name": "Child", "translation": [1, 2, 3], "rotation": [0, 0.6, 0, 0.8], "scale": [4, 5, 6] },
		{ "name": "Roue \u00e9", "matrix": [1, 2, 3, 0, 4, 5, 6, 0, 7, 8, 9, 0, 10, 11, 12, 1] },
		{ "name": "Root", "children": [2, 1] }, {}])");
	ASSERT_TRUE(model.has_value()) << report.error;
	ASSERT_EQ(model->nodes.size(), 4u);
	EXPECT_EQ(model->nodes[0].name, "Root");
	EXPECT_EQ(model->nodes[0].parent, kNoIndex);
	EXPECT_EQ(model->nodes[1].name, "Roue \xC3\xA9");
	EXPECT_EQ(model->nodes[1].parent, 0u);
	EXPECT_EQ(model->nodes[1].position, Vec3(10.0f, 11.0f, 12.0f));
	ASSERT_TRUE(model->nodes[1].linear.has_value());
	EXPECT_EQ(model->nodes[1].linear->column(0), Vec3(1.0f, 2.0f, 3.0f));
	EXPECT_EQ(model->nodes[1].linear->column(2), Vec3(7.0f, 8.0f, 9.0f));
	EXPECT_EQ(model->nodes[2].name, "Child");
	EXPECT_EQ(model->nodes[2].parent, 0u);
	EXPECT_EQ(model->nodes[2].position, Vec3(1.0f, 2.0f, 3.0f));
	EXPECT_EQ(model->nodes[2].rotation, Quat(0.0f, 0.6f, 0.0f, 0.8f));
	EXPECT_EQ(model->nodes[2].scale, Vec3(4.0f, 5.0f, 6.0f));
	EXPECT_EQ(model->nodes[3].name, "Node 4");
	EXPECT_EQ(model->nodes[3].parent, kNoIndex);
}

TEST_F(GltfReader, ReadsAGlb)
{
	// The JSON and the data in one file, each padded to 4 bytes.
	std::string json = std::format(R"({{ "asset": {{ "version": "2.0" }}, "nodes": [{{ "mesh": 0 }}], {}, {} }})", kSquareMesh, kSquareBuffers);
	const std::string uri = R"("uri": "Square.bin", )";
	json.erase(json.find(uri), uri.size());
	json.resize((json.size() + 3) / 4 * 4, ' ');
	const std::vector<std::byte> data = squareData();
	ByteWriter writer;
	writer.writeU32(0x46546C67);	// "glTF"
	writer.writeU32(2);
	writer.writeU32(static_cast<std::uint32_t>(12 + 8 + json.size() + 8 + data.size()));
	writer.writeU32(static_cast<std::uint32_t>(json.size()));
	writer.writeU32(0x4E4F534A);	// "JSON"
	writer.writeBytes(std::as_bytes(std::span(json)));
	writer.writeU32(static_cast<std::uint32_t>(data.size()));
	writer.writeU32(0x004E4942);	// "BIN"
	writer.writeBytes(data);
	const std::vector<std::byte> glb = writer.take();
	write("Model.glb", glb);
	const std::optional<SourceModel> model = readFile("Model.glb");
	ASSERT_TRUE(model.has_value()) << report.error;
	EXPECT_EQ(model->meshes.at(0).parts.at(0).triangles.vertices.at(2).position, Vec3(1.0f, 1.0f, 0.0f));
	EXPECT_EQ(files.size(), 1u);

	write("Model.glb", std::span(glb).first(glb.size() - 20));
	EXPECT_FALSE(readFile("Model.glb").has_value());
}

TEST_F(GltfReader, SaysWhatItIgnores)
{
	const std::optional<SourceModel> model = read(R"("cameras": [{ "type": "perspective", "perspective": { "yfov": 1, "znear": 0.1 } }], "nodes": [{ "camera": 0, "name": "Eye" }])");
	ASSERT_TRUE(model.has_value()) << report.error;
	EXPECT_EQ(model->nodes.size(), 1u);
	ASSERT_EQ(report.warnings.size(), 1u);
	EXPECT_EQ(report.warnings[0], "its cameras are ignored");
}

TEST_F(GltfReader, RefusesWhatItCannotRead)
{
	const std::string square = std::format(R"("nodes": [{{ "mesh": 0 }}], {}, {})", kSquareMesh, kSquareBuffers);
	expectRefused(square, "its data file Square.bin: the file does not exist");
	EXPECT_EQ(files.size(), 2u);	// the build watches the missing one as well

	const std::vector<std::byte> data = squareData();
	write("Square.bin", std::span(data).first(59));
	expectRefused(square, "its data file Square.bin: it is cut");
	write("Square.bin", squareData(4));
	expectRefused(square, "it is cut");	// a vertex past the last one
	write("Square.bin", data);
	EXPECT_TRUE(read(square).has_value()) << report.error;

	expectRefused(R"("extensionsUsed": ["KHR_draco_mesh_compression"], "extensionsRequired": ["KHR_draco_mesh_compression"])", "KHR_draco_mesh_compression");
	expectRefused(R"("nodes": [)", "JSON");
	expectRefused(R"("nodes": [{ "children": [1] }, { "children": [0] }])", "not a valid glTF");	// a loop
	EXPECT_FALSE(readFile("Missing.gltf").has_value());
	EXPECT_NE(report.error.find("does not exist"), std::string::npos) << report.error;
	// Five indices, and a normal of two numbers.
	expectRefused(std::format(R"("nodes": [], {}, {})", kSquareMesh, std::string(kSquareBuffers).replace(kSquareBuffers.find("\"count\": 6"), 10, "\"count\": 5")), "whole triangles");
	expectRefused(std::format(R"("nodes": [], {}, {})", kSquareMesh, std::string(kSquareBuffers).replace(kSquareBuffers.find("VEC3"), 4, "VEC2")), "part 0 of mesh \"Square\"");
}
