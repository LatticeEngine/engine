#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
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

#include "Asset/MotifFile.h"
#include "AssetTool/FbxReader.h"
#include "AssetTool/GltfReader.h"
#include "AssetTool/ModelConverter.h"
#include "IO/ByteWriter.h"

// ADR-0026, section 3: OBJ and FBX files, written by hand for each test.

namespace {
	using lattice::asset::MotifData;
	using lattice::asset::kNoIndex;
	using lattice::assettool::Report;
	using lattice::assettool::SourceMaterial;
	using lattice::assettool::SourceModel;
	using lattice::assettool::SourceNode;
	using lattice::assettool::SourcePart;
	using lattice::assettool::readFbx;
	using lattice::math::Quat;
	using lattice::math::Vec2;
	using lattice::math::Vec3;
	using lattice::math::Vec4;

	void expectNear(const Vec3& actual, const Vec3& expected, float tolerance = 1e-5f)
	{
		EXPECT_NEAR(actual.x, expected.x, tolerance);
		EXPECT_NEAR(actual.y, expected.y, tolerance);
		EXPECT_NEAR(actual.z, expected.z, tolerance);
	}

	// An image of 4 x 4 pixels of one colour, in a TGA file: the simplest one to write.
	std::string image(int red, int green, int blue, int alpha = 255)
	{
		std::string file{ 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 4, 0, 32, 0x28 };
		for (int i = 0; i < 16; ++i)
			for (const int channel : { blue, green, red, alpha })
				file += static_cast<char>(channel);
		return file;
	}

	// The axes and the unit of an FBX file, as its GlobalSettings give them: an axis and its sign.
	struct Axes {
		int right = 0;
		int rightSign = 1;
		int up = 1;
		int upSign = 1;
		int front = 2;
		int frontSign = 1;
		double unit = 100.0;	// in centimetres

		// From metres, y up, to this file.
		[[nodiscard]] std::array<double, 3> direction(double x, double y, double z) const
		{
			std::array<double, 3> v{};
			v[static_cast<std::size_t>(right)] = x * rightSign;
			v[static_cast<std::size_t>(up)] = y * upSign;
			v[static_cast<std::size_t>(front)] = z * frontSign;
			return v;
		}
		[[nodiscard]] std::string position(double x, double y, double z) const
		{
			const std::array<double, 3> v = direction(x, y, z);
			return std::format("{},{},{}", v[0] * 100.0 / unit, v[1] * 100.0 / unit, v[2] * 100.0 / unit);
		}
		[[nodiscard]] bool isMirrored() const
		{
			const bool isExchanged = (up - right + 3) % 3 != 1;
			return isExchanged != (rightSign * upSign * frontSign < 0);
		}
	};

	std::string fbx(std::string_view objects, std::string_view connections, const Axes& axes = {}, std::string_view creator = "Lattice tests")
	{
		return std::format(R"(; FBX 7.4.0 project file
FBXHeaderExtension:  {{
	FBXVersion: 7400
	Creator: "{}"
}}
Creator: "{}"
GlobalSettings:  {{
	Version: 1000
	Properties70:  {{
		P: "UpAxis", "int", "Integer", "",{}
		P: "UpAxisSign", "int", "Integer", "",{}
		P: "FrontAxis", "int", "Integer", "",{}
		P: "FrontAxisSign", "int", "Integer", "",{}
		P: "CoordAxis", "int", "Integer", "",{}
		P: "CoordAxisSign", "int", "Integer", "",{}
		P: "UnitScaleFactor", "double", "Number", "",{}
	}}
}}
Objects:  {{
{}
}}
Connections:  {{
{}
}}
)", creator, creator, axes.up, axes.upSign, axes.front, axes.frontSign, axes.right, axes.rightSign, axes.unit, objects, connections);
	}

	std::string node(int id, std::string_view name, std::string_view properties = "", std::string_view kind = "Mesh")
	{
		return std::format("\tModel: {}, \"Model::{}\", \"{}\" {{\n\t\tVersion: 232\n\t\tProperties70:  {{\n{}\n\t\t}}\n\t}}\n", id, name, kind, properties);
	}

	std::string vector(std::string_view name, std::string_view value) { return std::format("\t\t\tP: \"{}\", \"{}\", \"\", \"A\",{}\n", name, name, value); }
	std::string number(std::string_view name, double value) { return std::format("\t\t\tP: \"{}\", \"Number\", \"\", \"A\",{}\n", name, value); }
	std::string color(std::string_view name, std::string_view value) { return std::format("\t\t\tP: \"{}\", \"Color\", \"\", \"A\",{}\n", name, value); }

	std::string material(int id, std::string_view name, std::string_view properties, std::string_view shadingModel = "phong")
	{
		return std::format("\tMaterial: {}, \"Material::{}\", \"\" {{\n\t\tVersion: 102\n\t\tShadingModel: \"{}\"\n\t\tProperties70:  {{\n{}\n\t\t}}\n\t}}\n", id, name, shadingModel, properties);
	}

	std::string texture(int id, std::string_view relative, std::string_view absolute = "")
	{
		return std::format("\tTexture: {}, \"Texture::Image\", \"\" {{\n\t\tType: \"TextureVideoClip\"\n\t\tVersion: 202\n\t\tFileName: \"{}\"\n\t\tRelativeFilename: \"{}\"\n\t}}\n",
			id, absolute, relative);
	}

	// One triangle, in the plane of x and y.
	std::string triangle(int id, std::string_view layers = "")
	{
		return std::format("\tGeometry: {}, \"Geometry::Triangle\", \"Mesh\" {{\n\t\tVertices: *9 {{\n\t\t\ta: 0,0,0,1,0,0,0,1,0\n\t\t}}\n"
			"\t\tPolygonVertexIndex: *3 {{\n\t\t\ta: 0,1,-3\n\t\t}}\n\t\tGeometryVersion: 124\n{}\t}}\n", id, layers);
	}

	std::string connect(int child, int parent) { return std::format("\tC: \"OO\",{},{}\n", child, parent); }
	std::string connect(int child, int parent, std::string_view property) { return std::format("\tC: \"OP\",{},{}, \"{}\"\n", child, parent, property); }

	class FbxReader : public ::testing::Test {
	protected:
		void SetUp() override
		{
			// Letters a Windows path only keeps in UTF-8 or UTF-16, and a space.
			folder = std::filesystem::path(testing::TempDir()) / std::filesystem::path(u8"lattice fbx \u00e9")
				/ testing::UnitTest::GetInstance()->current_test_info()->name();
			std::filesystem::create_directories(folder);
		}

		void TearDown() override
		{
			std::error_code ignored;
			std::filesystem::remove_all(folder, ignored);
		}

		void write(const std::filesystem::path& name, std::string_view contents) const
		{
			std::filesystem::create_directories((folder / name).parent_path());
			std::ofstream file(folder / name, std::ios::binary);
			file.write(contents.data(), static_cast<std::streamsize>(contents.size()));
		}

		std::optional<SourceModel> read(const char* name, std::string_view contents)
		{
			write(name, contents);
			report = {};
			files.clear();
			std::optional<SourceModel> result = readFbx(folder / name, files, report);
			EXPECT_EQ(result.has_value(), report.error.empty());
			return result;
		}
		std::optional<SourceModel> readObj(std::string_view contents) { return read("Model.obj", contents); }

		void expectRefused(const char* name, std::string_view contents, std::string_view why)
		{
			EXPECT_FALSE(read(name, contents).has_value());
			EXPECT_NE(report.error.find(why), std::string::npos) << report.error;
		}

		[[nodiscard]] bool warnsAbout(std::string_view what) const
		{
			return std::ranges::any_of(report.warnings, [&](const std::string& warning) { return warning.find(what) != std::string::npos; });
		}

		// The only material of a .mtl file, on a triangle.
		SourceMaterial mtl(std::string_view lines)
		{
			write("Model.mtl", std::format("newmtl Paint\n{}\n", lines));
			model = readObj("mtllib Model.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl Paint\nf 1 2 3\n");
			EXPECT_TRUE(model.has_value()) << report.error;
			return model ? model->materials.at(0) : SourceMaterial{};
		}

		// The same of an .fbx file, with textures connected to the material 3.
		SourceMaterial fbxMaterial(std::string_view properties, std::string_view textures = "", std::string_view connections = "",
			std::string_view shadingModel = "phong", std::string_view creator = "Lattice tests")
		{
			model = read("Model.fbx", fbx(triangle(1) + node(2, "Thing") + material(3, "Paint", properties, shadingModel) + std::string(textures),
				connect(1, 2) + connect(2, 0) + connect(3, 2) + std::string(connections), {}, creator));
			EXPECT_TRUE(model.has_value()) << report.error;
			return model ? model->materials.at(0) : SourceMaterial{};
		}

		std::filesystem::path folder;
		std::optional<SourceModel> model;
		Report report;
		std::vector<std::filesystem::path> files;
	};

	// --- The same cube in the three formats ---

	// Per face: its 4 corners, counter-clockwise from the bottom left of its image, and its normal.
	struct Face {
		std::array<std::array<double, 3>, 4> corners;
		std::array<double, 3> normal;
	};
	constexpr double h = 0.5;
	constexpr std::array<Face, 6> kFaces{ {
		{ { { { -h, -h, h }, { h, -h, h }, { h, h, h }, { -h, h, h } } }, { 0, 0, 1 } },
		{ { { { h, -h, h }, { h, -h, -h }, { h, h, -h }, { h, h, h } } }, { 1, 0, 0 } },
		{ { { { h, -h, -h }, { -h, -h, -h }, { -h, h, -h }, { h, h, -h } } }, { 0, 0, -1 } },
		{ { { { -h, -h, -h }, { -h, -h, h }, { -h, h, h }, { -h, h, -h } } }, { -1, 0, 0 } },
		{ { { { -h, h, h }, { h, h, h }, { h, h, -h }, { -h, h, -h } } }, { 0, 1, 0 } },
		{ { { { -h, -h, -h }, { h, -h, -h }, { h, -h, h }, { -h, -h, h } } }, { 0, -1, 0 } },
	} };
	constexpr std::array<std::array<int, 2>, 4> kUvs{ { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } } };	// (0, 0) at the bottom left

	// The first 3 faces have an image, the others a colour. nodeProperties places the cube.
	std::string cubeFbx(const Axes& axes, std::string_view nodeProperties = "")
	{
		std::string vertices, indices, normals, uvs, uvIndices, materials;
		for (std::size_t f = 0; f < kFaces.size(); ++f) {
			for (std::size_t i = 0; i < 4; ++i) {
				// In a mirror, a triangle turns the other way round.
				const std::size_t c = axes.isMirrored() ? (4 - i) % 4 : i;
				const std::array<double, 3>& corner = kFaces[f].corners[c];
				const std::array<double, 3> normal = axes.direction(kFaces[f].normal[0], kFaces[f].normal[1], kFaces[f].normal[2]);
				vertices += axes.position(corner[0], corner[1], corner[2]) + ",";
				normals += std::format("{},{},{},", normal[0], normal[1], normal[2]);
				uvs += std::format("{},{},", kUvs[c][0], kUvs[c][1]);
				const std::size_t index = f * 4 + i;
				indices += i == 3 ? std::format("-{},", index + 1) : std::format("{},", index);	// the last one of a face
				uvIndices += std::format("{},", index);
			}
			materials += f < 3 ? "0," : "1,";
		}
		for (std::string* list : { &vertices, &indices, &normals, &uvs, &uvIndices, &materials })
			list->pop_back();
		const std::string geometry = std::format(R"(	Geometry: 1, "Geometry::Cube", "Mesh" {{
		Vertices: *72 {{
			a: {}
		}}
		PolygonVertexIndex: *24 {{
			a: {}
		}}
		GeometryVersion: 124
		LayerElementNormal: 0 {{
			Version: 101
			Name: ""
			MappingInformationType: "ByPolygonVertex"
			ReferenceInformationType: "Direct"
			Normals: *72 {{
				a: {}
			}}
		}}
		LayerElementUV: 0 {{
			Version: 101
			Name: "UVMap"
			MappingInformationType: "ByPolygonVertex"
			ReferenceInformationType: "IndexToDirect"
			UV: *48 {{
				a: {}
			}}
			UVIndex: *24 {{
				a: {}
			}}
		}}
		LayerElementMaterial: 0 {{
			Version: 101
			Name: ""
			MappingInformationType: "ByPolygon"
			ReferenceInformationType: "IndexToDirect"
			Materials: *6 {{
				a: {}
			}}
		}}
		Layer: 0 {{
			Version: 100
			LayerElement:  {{
				Type: "LayerElementNormal"
				TypedIndex: 0
			}}
			LayerElement:  {{
				Type: "LayerElementUV"
				TypedIndex: 0
			}}
			LayerElement:  {{
				Type: "LayerElementMaterial"
				TypedIndex: 0
			}}
		}}
	}}
)", vertices, indices, normals, uvs, uvIndices, materials);
		return fbx(geometry + node(2, "Cube", nodeProperties) + material(3, "Paint", color("DiffuseColor", "0.8,0.8,0.8") + number("ShininessExponent", 6))
			+ material(4, "Plain", color("DiffuseColor", "0.25,0.5,0.75") + number("ShininessExponent", 6)) + texture(5, "Paint.tga"),
			connect(1, 2) + connect(2, 0) + connect(3, 2) + connect(4, 2) + connect(5, 3, "DiffuseColor"), axes);
	}

	std::string cubeObj()
	{
		std::string text = "mtllib Cube.mtl\no Cube\n";
		for (const Face& face : kFaces) {
			for (std::size_t i = 0; i < 4; ++i)
				text += std::format("v {} {} {}\nvt {} {}\n", face.corners[i][0], face.corners[i][1], face.corners[i][2], kUvs[i][0], kUvs[i][1]);
			text += std::format("vn {} {} {}\n", face.normal[0], face.normal[1], face.normal[2]);
		}
		for (std::size_t f = 0; f < kFaces.size(); ++f) {
			text += f == 0 ? "usemtl Paint\n" : f == 3 ? "usemtl Plain\n" : "";
			text += std::format("f {0}/{0}/{4} {1}/{1}/{4} {2}/{2}/{4} {3}/{3}/{4}\n", f * 4 + 1, f * 4 + 2, f * 4 + 3, f * 4 + 4, f + 1);
		}
		return text;
	}
	constexpr std::string_view kCubeMtl = "newmtl Paint\nKd 1 1 1\nNs 6\nmap_Kd Paint.tga\nnewmtl Plain\nKd 0.25 0.5 0.75\nNs 6\n";

	// nodeMembers places the cube. Its data goes in Cube.bin.
	std::string cubeGltf(std::vector<std::byte>& data, std::string_view nodeMembers = "")
	{
		lattice::io::ByteWriter writer;
		for (const Face& face : kFaces)
			for (std::size_t i = 0; i < 4; ++i) {
				for (const double value : face.corners[i])
					writer.writeFloat(static_cast<float>(value));
				for (const double value : face.normal)
					writer.writeFloat(static_cast<float>(value));
				writer.writeFloat(static_cast<float>(kUvs[i][0]));
				writer.writeFloat(static_cast<float>(1 - kUvs[i][1]));
			}
		for (std::uint16_t f = 0; f < 6; ++f)
			for (const int i : { 0, 1, 2, 2, 3, 0 })	// a glTF file has triangles: these are the ones ufbx makes of a square
				writer.writeU16(static_cast<std::uint16_t>(f * 4 + i));
		data = writer.take();
		return std::format(R"({{ "asset": {{ "version": "2.0" }}, "nodes": [{{ "name": "Cube", "mesh": 0{} }}],
			"meshes": [{{ "name": "Cube", "primitives": [
				{{ "attributes": {{ "POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2 }}, "indices": 3, "material": 0 }},
				{{ "attributes": {{ "POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2 }}, "indices": 4, "material": 1 }}] }}],
			"materials": [{{ "name": "Paint", "pbrMetallicRoughness": {{ "baseColorTexture": {{ "index": 0 }}, "metallicFactor": 0, "roughnessFactor": 0.5 }} }},
				{{ "name": "Plain", "pbrMetallicRoughness": {{ "baseColorFactor": [0.25, 0.5, 0.75, 1], "metallicFactor": 0, "roughnessFactor": 0.5 }} }}],
			"textures": [{{ "source": 0 }}], "images": [{{ "uri": "Paint.tga" }}],
			"buffers": [{{ "uri": "Cube.bin", "byteLength": 840 }}],
			"bufferViews": [{{ "buffer": 0, "byteLength": 768, "byteStride": 32 }}, {{ "buffer": 0, "byteOffset": 768, "byteLength": 72 }}],
			"accessors": [{{ "bufferView": 0, "componentType": 5126, "count": 24, "type": "VEC3" }},
				{{ "bufferView": 0, "byteOffset": 12, "componentType": 5126, "count": 24, "type": "VEC3" }},
				{{ "bufferView": 0, "byteOffset": 24, "componentType": 5126, "count": 24, "type": "VEC2" }},
				{{ "bufferView": 1, "componentType": 5123, "count": 18, "type": "SCALAR" }},
				{{ "bufferView": 1, "byteOffset": 36, "componentType": 5123, "count": 18, "type": "SCALAR" }}] }})", nodeMembers);
	}

	// Metres or not, y or z up, right-handed or left-handed.
	constexpr std::array<Axes, 7> kAxes{ {
		{},
		{ .unit = 1.0 },														// Maya
		{ .up = 2, .front = 1, .frontSign = -1, .unit = 0.1 },					// 3ds Max
		{ .right = 0, .rightSign = -1, .up = 2, .front = 1, .unit = 1.0 },		// Unreal, turned
		{ .right = 1, .up = 2, .front = 0, .unit = 100.0 },
		{ .frontSign = -1, .unit = 1.0 },										// left-handed
		{ .right = 2, .rightSign = -1, .up = 0, .upSign = -1, .front = 1, .frontSign = -1, .unit = 1.0 },
	} };
}

class CubeFormats : public FbxReader {
protected:
	void SetUp() override
	{
		FbxReader::SetUp();
		write("Paint.tga", image(200, 100, 50));
		write("Cube.mtl", kCubeMtl);
	}

	MotifData convert(const std::optional<SourceModel>& source)
	{
		EXPECT_TRUE(source.has_value()) << report.error;
		std::optional<MotifData> motif = source ? lattice::assettool::convertModel(*source, {}, report) : std::nullopt;
		EXPECT_TRUE(motif.has_value()) << report.error;
		EXPECT_TRUE(report.warnings.empty()) << report.warnings[0];
		return motif ? std::move(*motif) : MotifData{};
	}

	MotifData gltf(std::string_view nodeMembers = "")
	{
		std::vector<std::byte> data;
		write("Cube.gltf", cubeGltf(data, nodeMembers));
		write("Cube.bin", { reinterpret_cast<const char*>(data.data()), data.size() });
		report = {};
		return convert(lattice::assettool::readGltf(folder / "Cube.gltf", files, report));
	}
};

TEST_F(CubeFormats, TheThreeFormatsGiveTheSameMotif)
{
	const MotifData motif = gltf();
	ASSERT_EQ(motif.meshes.size(), 1u);
	ASSERT_EQ(motif.meshes[0].parts.size(), 2u);
	EXPECT_EQ(motif.meshes[0].parts[0].triangles.vertices.size(), 12u);
	const std::vector<std::byte> expected = lattice::asset::encodeMotifFile(motif);

	for (const MotifData& other : { convert(read("Cube.obj", cubeObj())), convert(read("Cube.fbx", cubeFbx({}))), convert(read("Cube.fbx", cubeFbx({ .unit = 1.0 }))),
			convert(read("Cube.fbx", cubeFbx({ .up = 2, .front = 1, .frontSign = -1, .unit = 1.0 }))) }) {
		// These say what is different; the last line forgets nothing.
		ASSERT_EQ(other.meshes.size(), 1u);
		ASSERT_EQ(other.meshes[0].parts.size(), 2u);
		for (std::size_t p = 0; p < 2; ++p) {
			EXPECT_EQ(other.meshes[0].parts[p].triangles.indices, motif.meshes[0].parts[p].triangles.indices);
			ASSERT_EQ(other.meshes[0].parts[p].triangles.vertices.size(), motif.meshes[0].parts[p].triangles.vertices.size());
			for (std::size_t i = 0; i < other.meshes[0].parts[p].triangles.vertices.size(); ++i) {
				const lattice::renderer::Vertex& a = other.meshes[0].parts[p].triangles.vertices[i];
				const lattice::renderer::Vertex& b = motif.meshes[0].parts[p].triangles.vertices[i];
				EXPECT_TRUE(a.position == b.position && a.normal == b.normal && a.uv == b.uv && a.tangent == b.tangent) << "vertex " << i << " of part " << p;
			}
			EXPECT_EQ(other.materials.at(p).baseColor, motif.materials.at(p).baseColor);
			EXPECT_EQ(other.materials.at(p).roughness, motif.materials.at(p).roughness);
		}
		EXPECT_TRUE(lattice::asset::encodeMotifFile(other) == expected);
	}
}

TEST_F(CubeFormats, TheUnitAndTheAxesOfAnFbxFileChangeNothing)
{
	const MotifData expected = gltf(R"(, "translation": [1, 2, 3], "scale": [1, 2, 3], "rotation": [0, 0.70710678, 0, 0.70710678])");
	for (std::size_t i = 0; i < kAxes.size(); ++i) {
		SCOPED_TRACE(i);
		const Axes& axes = kAxes[i];
		// A quarter turn around y. Around the axis of the file that points down, or in a mirror, it is the other way.
		std::array<double, 3> angles{};
		angles[static_cast<std::size_t>(axes.up)] = 90.0 * axes.upSign * (axes.isMirrored() ? -1 : 1);
		std::array<double, 3> scale{};
		scale[static_cast<std::size_t>(axes.right)] = 1.0;
		scale[static_cast<std::size_t>(axes.up)] = 2.0;
		scale[static_cast<std::size_t>(axes.front)] = 3.0;
		const MotifData motif = convert(read("Cube.fbx", cubeFbx(axes, vector("Lcl Translation", axes.position(1, 2, 3))
			+ vector("Lcl Rotation", std::format("{},{},{}", angles[0], angles[1], angles[2])) + vector("Lcl Scaling", std::format("{},{},{}", scale[0], scale[1], scale[2])))));
		ASSERT_EQ(motif.nodes.size(), 1u);
		expectNear(motif.nodes[0].position, expected.nodes[0].position);
		expectNear(motif.nodes[0].scale, expected.nodes[0].scale);
		for (const Vec3& axis : { Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f) })
			expectNear(motif.nodes[0].rotation * axis, expected.nodes[0].rotation * axis);

		ASSERT_EQ(motif.meshes.size(), 1u);
		ASSERT_EQ(motif.meshes[0].parts.size(), 2u);
		for (std::size_t p = 0; p < 2; ++p) {
			// A mirrored file starts its faces at another corner: the order of the vertices is not the same.
			const lattice::renderer::MeshData& mesh = motif.meshes[0].parts[p].triangles;
			const lattice::renderer::MeshData& other = expected.meshes[0].parts[p].triangles;
			ASSERT_EQ(mesh.vertices.size(), other.vertices.size());
			ASSERT_EQ(mesh.indices.size(), other.indices.size());
			for (const lattice::renderer::Vertex& vertex : mesh.vertices)
				EXPECT_TRUE(std::ranges::any_of(other.vertices, [&](const lattice::renderer::Vertex& v) {
					return (v.position - vertex.position).length() < 1e-5f && (v.normal - vertex.normal).length() < 1e-5f && v.uv == vertex.uv
						&& (Vec3(v.tangent.x, v.tangent.y, v.tangent.z) - Vec3(vertex.tangent.x, vertex.tangent.y, vertex.tangent.z)).length() < 1e-5f && v.tangent.w == vertex.tangent.w;
				}));
			for (std::size_t t = 0; t < mesh.indices.size(); t += 3) {	// clockwise from outside, as the engine wants
				const auto& a = mesh.vertices[mesh.indices[t]];
				const Vec3 across = (mesh.vertices[mesh.indices[t + 1]].position - a.position).crossProduct(mesh.vertices[mesh.indices[t + 2]].position - a.position);
				const auto& b = other.vertices[other.indices[0]];
				const Vec3 reference = (other.vertices[other.indices[1]].position - b.position).crossProduct(other.vertices[other.indices[2]].position - b.position);
				EXPECT_GT(across.dotProduct(a.normal) * reference.dotProduct(b.normal), 0.0f);
			}
		}
	}
}

// --- OBJ ---

TEST_F(FbxReader, ReadsTheObjectsOfAnObjFile)
{
	const std::optional<SourceModel> read = readObj("v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvt 0.25 0.25\nvn 0 0 2\n"
		"o Square\nf 1/1/1 2/1/1 3/1/1 4/1/1\no Bare\nf 1 2 3\n");
	ASSERT_TRUE(read.has_value()) << report.error;
	ASSERT_EQ(read->nodes.size(), 2u);
	EXPECT_EQ(read->nodes[0].name, "Square");
	EXPECT_EQ(read->nodes[0].parent, kNoIndex);
	EXPECT_EQ(read->nodes[1].name, "Bare");
	const SourcePart& square = read->meshes.at(read->nodes[0].mesh).parts.at(0);
	EXPECT_EQ(square.triangles.indices.size(), 6u);
	EXPECT_EQ(square.triangles.vertices[0].uv, Vec2(0.25f, 0.75f));	// from the top of the image
	EXPECT_TRUE(square.hasNormals);
	EXPECT_TRUE(square.hasUvs);
	EXPECT_EQ(square.material, kNoIndex);
	const SourcePart& bare = read->meshes.at(read->nodes[1].mesh).parts.at(0);
	EXPECT_EQ(bare.triangles.vertices.at(1).position, Vec3(1.0f, 0.0f, 0.0f));	// one unit is one metre
	EXPECT_EQ(bare.triangles.vertices[1].normal, Vec3(0.0f, 0.0f, 1.0f));	// computed
	EXPECT_FALSE(bare.hasUvs);
	EXPECT_EQ(files.size(), 1u);
	EXPECT_TRUE(report.warnings.empty());
}

// Two triangles that share an edge, one flat on the floor and one upright.
TEST_F(FbxReader, MissingNormalsAreSmoothWhereTheFileSaysSo)
{
	const auto normals = [&](std::string_view smoothing) {
		const std::optional<SourceModel> read = readObj(std::format("v 0 0 0\nv 1 0 0\nv 0 0 1\nv 0 1 0\n{}\nf 1 3 2\nf 1 2 4\n", smoothing));
		std::vector<Vec3> found;
		if (read)
			for (const auto& vertex : read->meshes.at(0).parts.at(0).triangles.vertices)
				if (vertex.position == Vec3(1.0f, 0.0f, 0.0f))	// on the edge
					found.push_back(vertex.normal);
		return found;
	};
	for (const std::string_view hard : { "", "s off", "s 0", "s 1\ns 0", "s 0\r" }) {
		SCOPED_TRACE(hard);
		const std::vector<Vec3> found = normals(hard);
		ASSERT_EQ(found.size(), 2u);
		expectNear(found[0], Vec3(0.0f, 1.0f, 0.0f));
		expectNear(found[1], Vec3(0.0f, 0.0f, 1.0f));
	}
	const std::vector<Vec3> found = normals("s 1");
	ASSERT_EQ(found.size(), 2u);
	const float half = std::sqrt(0.5f);
	expectNear(found[0], Vec3(0.0f, half, half));
	expectNear(found[1], Vec3(0.0f, half, half));
}

TEST_F(FbxReader, AShininessBecomesARoughness)
{
	SourceMaterial paint = mtl("Kd 0.1 0.2 0.3\nKe 4 5 6\nNs 30");
	EXPECT_EQ(paint.name, "Paint");
	EXPECT_EQ(paint.baseColor, Vec4(0.1f, 0.2f, 0.3f, 1.0f));
	EXPECT_EQ(paint.emissive, Vec3(4.0f, 5.0f, 6.0f));
	EXPECT_FLOAT_EQ(paint.roughness, 0.25f);	// sqrt(2 / 32)
	EXPECT_EQ(paint.metallic, 0.0f);
	EXPECT_FALSE(paint.masked);
	EXPECT_TRUE(report.warnings.empty());

	// The newer lines win, wherever they are.
	paint = mtl("Pr 0.7\nPm 0.9\nNs 30");
	EXPECT_FLOAT_EQ(paint.roughness, 0.7f);
	EXPECT_FLOAT_EQ(paint.metallic, 0.9f);
	paint = mtl("Pm 0.9\nNs 30");
	EXPECT_FLOAT_EQ(paint.roughness, 0.25f);
	EXPECT_FLOAT_EQ(mtl("Ns 0").roughness, 1.0f);
	EXPECT_EQ(mtl("").roughness, SourceMaterial{}.roughness);
	EXPECT_EQ(mtl("").baseColor, Vec4(1.0f, 1.0f, 1.0f, 1.0f));

	paint = mtl("d 0.3");
	EXPECT_FALSE(paint.masked);
	EXPECT_EQ(paint.baseColor.w, 1.0f);
	EXPECT_TRUE(warnsAbout("solid"));
}

TEST_F(FbxReader, ReadsTheImagesOfAnMtlFile)
{
	write("images/Color.tga", image(200, 100, 50));
	for (const char* name : { "Rough.tga", "Metal.tga", "Glow.tga", "Holes.tga", "Shine.tga" })
		write(name, image(90, 90, 90));
	write("Relief.tga", image(128, 128, 255));
	const SourceMaterial paint = mtl("Kd 0.5 1 1\nmap_Kd images\\Color.tga\nmap_Pr Rough.tga\nmap_Pm Metal.tga\nmap_Ke Glow.tga\nmap_d Holes.tga\nmap_Bump -bm 0.5 Relief.tga\nmap_Ns Shine.tga");
	ASSERT_TRUE(model.has_value());
	EXPECT_EQ(paint.baseColor, Vec4(0.5f, 1.0f, 1.0f, 1.0f));	// a .mtl multiplies
	EXPECT_EQ(paint.emissive, Vec3(1.0f, 1.0f, 1.0f));
	EXPECT_EQ(paint.roughness, 1.0f);
	EXPECT_EQ(paint.metallic, 1.0f);
	EXPECT_EQ(paint.normalScale, 0.5f);
	EXPECT_TRUE(paint.masked);
	EXPECT_TRUE(paint.twoSided);
	const auto nameOf = [&](std::uint32_t map) { return map != kNoIndex ? model->images.at(map).name : std::string("none"); };
	EXPECT_EQ(nameOf(paint.baseColorMap), "Color.tga");
	EXPECT_EQ(nameOf(paint.roughnessMap), "Rough.tga");
	EXPECT_EQ(nameOf(paint.metallicMap), "Metal.tga");
	EXPECT_EQ(nameOf(paint.emissiveMap), "Glow.tga");
	EXPECT_EQ(nameOf(paint.opacityMap), "Holes.tga");
	EXPECT_EQ(nameOf(paint.normalMap), "Relief.tga");
	EXPECT_EQ(model->images.size(), 6u);
	EXPECT_EQ(files.size(), 8u);	// the model, its .mtl and the images: the build watches them
	EXPECT_TRUE(warnsAbout("something else than colour"));	// map_Ns
	EXPECT_TRUE(warnsAbout("holes elsewhere"));
}

TEST_F(FbxReader, AnImageOfHeightsIsNotANormalMap)
{
	write("Heights.tga", image(90, 91, 90));
	EXPECT_EQ(mtl("bump Heights.tga").normalMap, kNoIndex);
	EXPECT_TRUE(warnsAbout("heights"));
}

TEST_F(FbxReader, MaterialsShareTheirImages)
{
	write("Color.tga", image(200, 100, 50));
	write("Model.mtl", "newmtl A\nmap_Kd Color.tga\nnewmtl B\nmap_Kd Color.tga\nnewmtl Unused\nmap_Kd Missing.tga\n");
	const std::optional<SourceModel> read = readObj("mtllib Model.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl A\nf 1 2 3\nusemtl B\nf 1 2 3\n");
	ASSERT_TRUE(read.has_value()) << report.error;
	EXPECT_EQ(read->materials.size(), 2u);
	EXPECT_EQ(read->images.size(), 1u);
	EXPECT_EQ(files.size(), 3u);
	const auto& parts = read->meshes.at(0).parts;
	ASSERT_EQ(parts.size(), 2u);
	EXPECT_EQ(read->materials[parts[1].material].name, "B");
}

TEST_F(FbxReader, FindsTheMtlFileUnderTheNameOfTheModel)
{
	constexpr std::string_view kModel = "mtllib Renamed.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl Paint\nf 1 2 3\n";
	expectRefused("Model.obj", kModel, ".mtl file does not exist");
	write("Model.mtl", "newmtl Paint\nKd 0.5 0.5 0.5\n");
	const std::optional<SourceModel> read = readObj(kModel);
	ASSERT_TRUE(read.has_value()) << report.error;
	EXPECT_EQ(read->materials.at(0).baseColor.x, 0.5f);
	EXPECT_EQ(files.size(), 2u);
}

TEST_F(FbxReader, RefusesADamagedFile)
{
	expectRefused("Model.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 9\n", "uses vertices it does not have");
	expectRefused("Model.fbx", "", "it is empty");
	expectRefused("Model.fbx", "not a model", "it is ");
	const std::string whole = cubeFbx({});
	expectRefused("Model.fbx", std::string_view(whole).substr(0, whole.size() / 2), "it is ");
	EXPECT_FALSE(readFbx(folder / "Nothing.fbx", files, report).has_value());
	EXPECT_NE(report.error.find("does not exist"), std::string::npos);

	write("Model.mtl", "newmtl Paint\nmap_Kd textures/Missing.png\n");
	expectRefused("Model.obj", "mtllib Model.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl Paint\nf 1 2 3\n", "image \"Missing.png\": the file does not exist");
}

TEST_F(FbxReader, SaysWhatIsIgnoredInAnObjFile)
{
	ASSERT_TRUE(readObj("v 0 0 0 1 0 0\nv 1 0 0 1 0 0\nv 0 1 0 1 0 0\nf 1 2 3\nf 1 2\n").has_value()) << report.error;
	EXPECT_TRUE(warnsAbout("points and lines"));
	EXPECT_TRUE(warnsAbout("colours of its vertices"));
}

// --- FBX ---

TEST_F(FbxReader, ReadsTheTreeOfAnFbxFile)
{
	const std::string quarter = vector("Lcl Rotation", "0,90,0");
	const std::optional<SourceModel> read = this->read("Model.fbx", fbx(triangle(1) + node(2, "Car", vector("Lcl Translation", "100,0,0"), "Null") + node(3, "Wheel", quarter) + node(4, "Other"),
		connect(2, 0) + connect(3, 2) + connect(4, 2) + connect(1, 3) + connect(1, 4), { .unit = 1.0 }));
	ASSERT_TRUE(read.has_value()) << report.error;
	ASSERT_EQ(read->nodes.size(), 3u);
	EXPECT_EQ(read->nodes[0].name, "Car");
	EXPECT_EQ(read->nodes[0].mesh, kNoIndex);
	expectNear(read->nodes[0].position, Vec3(1.0f, 0.0f, 0.0f));	// 100 cm
	EXPECT_EQ(read->nodes[1].parent, 0u);
	expectNear(read->nodes[1].rotation * Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, -1.0f));
	EXPECT_EQ(read->nodes[2].parent, 0u);
	EXPECT_EQ(read->nodes[1].mesh, read->nodes[2].mesh);	// one mesh, twice
	ASSERT_EQ(read->meshes.size(), 1u);
	expectNear(read->meshes[0].parts.at(0).triangles.vertices.at(1).position, Vec3(0.01f, 0.0f, 0.0f));
	EXPECT_TRUE(report.warnings.empty());
}

TEST_F(FbxReader, TwoNodesCanShowTheSameMeshWithOtherMaterials)
{
	const std::optional<SourceModel> read = this->read("Model.fbx", fbx(triangle(1) + node(2, "Red") + node(3, "Blue") + material(4, "Red", "") + material(5, "Blue", ""),
		connect(2, 0) + connect(3, 0) + connect(1, 2) + connect(1, 3) + connect(4, 2) + connect(5, 3)));
	ASSERT_TRUE(read.has_value()) << report.error;
	ASSERT_EQ(read->nodes.size(), 2u);
	for (const SourceNode& shown : read->nodes)
		EXPECT_EQ(read->materials.at(read->meshes.at(shown.mesh).parts.at(0).material).name, shown.name);
}

TEST_F(FbxReader, ATransformOfTheMeshAloneMovesItsVertices)
{
	const std::optional<SourceModel> read = this->read("Model.fbx", fbx(triangle(1) + node(2, "Parent", vector("GeometricTranslation", "0,5,0")) + node(3, "Child", "", "Null"),
		connect(2, 0) + connect(3, 2) + connect(1, 2)));
	ASSERT_TRUE(read.has_value()) << report.error;
	ASSERT_EQ(read->nodes.size(), 2u);
	expectNear(read->nodes[0].position, Vec3(0.0f, 0.0f, 0.0f));
	expectNear(read->nodes[1].position, Vec3(0.0f, 0.0f, 0.0f));	// it does not follow
	expectNear(read->meshes.at(0).parts.at(0).triangles.vertices.at(0).position, Vec3(0.0f, 5.0f, 0.0f));
}

TEST_F(FbxReader, HiddenObjectsAndCoarseLevelsAreLeftOut)
{
	std::optional<SourceModel> read = this->read("Model.fbx", fbx(triangle(1) + node(2, "Collision", number("Visibility", 0)), connect(2, 0) + connect(1, 2)));
	ASSERT_TRUE(read.has_value()) << report.error;
	EXPECT_EQ(read->nodes.at(0).mesh, kNoIndex);
	EXPECT_TRUE(warnsAbout("hidden objects"));

	read = this->read("Model.fbx", fbx(triangle(1) + node(2, "Tree", "", "LodGroup") + node(3, "Fine") + node(4, "Coarse")
			+ "\tNodeAttribute: 5, \"NodeAttribute::Tree\", \"LodGroup\" {\n\t\tTypeFlags: \"LodGroup\"\n\t}\n",
		connect(5, 2) + connect(2, 0) + connect(3, 2) + connect(4, 2) + connect(1, 3) + connect(1, 4)));
	ASSERT_TRUE(read.has_value()) << report.error;
	ASSERT_EQ(read->nodes.size(), 2u);
	EXPECT_EQ(read->nodes[1].name, "Fine");
	EXPECT_TRUE(warnsAbout("levels of detail"));
}

TEST_F(FbxReader, ConvertsTheOlderMaterialsOfAnFbxFile)
{
	SourceMaterial paint = fbxMaterial(color("DiffuseColor", "0.2,0.4,0.6") + number("DiffuseFactor", 0.5) + color("EmissiveColor", "1,0.5,0") + number("EmissiveFactor", 10) + number("ShininessExponent", 30));
	EXPECT_EQ(paint.name, "Paint");
	expectNear(Vec3(paint.baseColor.x, paint.baseColor.y, paint.baseColor.z), Vec3(0.1f, 0.2f, 0.3f));
	expectNear(paint.emissive, Vec3(10.0f, 5.0f, 0.0f));
	EXPECT_FLOAT_EQ(paint.roughness, 0.25f);
	EXPECT_EQ(paint.metallic, 0.0f);
	EXPECT_TRUE(report.warnings.empty());
	EXPECT_EQ(fbxMaterial(color("DiffuseColor", "1,1,1"), "", "", "lambert").roughness, 1.0f);

	// Files of 3ds Max say that all is transparent, then that it is not.
	EXPECT_FALSE(fbxMaterial(color("TransparentColor", "1,1,1") + number("TransparencyFactor", 1) + number("Opacity", 1)).masked);
	EXPECT_TRUE(report.warnings.empty());
	EXPECT_FALSE(fbxMaterial(color("TransparentColor", "1,1,1") + number("TransparencyFactor", 0.7)).masked);
	EXPECT_TRUE(warnsAbout("solid"));
}

// Blender keeps the metal and the roughness in the older values, in its own way.
TEST_F(FbxReader, ReadsTheMetalAndRoughnessOfBlender)
{
	const SourceMaterial paint = fbxMaterial(number("Shininess", 25) + number("ShininessExponent", 25) + number("ReflectionFactor", 0.75), "", "", "Phong", "Blender (stable FBX IO) - 4.2.0 - 5.12.0");
	EXPECT_NEAR(paint.roughness, 0.5f, 1e-5f);
	EXPECT_NEAR(paint.metallic, 0.75f, 1e-5f);
}

TEST_F(FbxReader, ReadsTheImagesOfAnFbxFile)
{
	// Beside the model, whatever the folders of the artist. Its grey is not used: the image replaces it.
	write("Color.tga", image(200, 100, 50));
	write("Relief.tga", image(128, 128, 255));
	const SourceMaterial paint = fbxMaterial(color("DiffuseColor", "0.5,0.5,0.5"),
		texture(10, "..\\..\\work\\Color.tga", "D:\\artist\\work\\Color.tga") + texture(11, "", "D:\\artist\\Relief.tga"),
		connect(10, 3, "DiffuseColor") + connect(10, 3, "TransparentColor") + connect(11, 3, "NormalMap"));
	ASSERT_TRUE(model.has_value());
	EXPECT_EQ(paint.baseColor, Vec4(1.0f, 1.0f, 1.0f, 1.0f));
	EXPECT_EQ(model->images.at(paint.baseColorMap).name, "Color.tga");
	EXPECT_EQ(paint.opacityMap, paint.baseColorMap);
	EXPECT_TRUE(paint.masked);
	EXPECT_EQ(model->images.at(paint.normalMap).name, "Relief.tga");
	EXPECT_EQ(files.size(), 3u);

	// Inside the file, in base 64: nothing else is opened.
	std::filesystem::remove(folder / "Color.tga");
	const SourceMaterial packed = fbxMaterial("", texture(10, "Color.tga", "D:\\artist\\Color.tga")
			+ "\tVideo: 12, \"Video::Image\", \"Clip\" {\n\t\tType: \"Clip\"\n\t\tFilename: \"D:\\artist\\Color.tga\"\n\t\tRelativeFilename: \"Color.tga\"\n\t\tContent: ,\n\t\t\"TGF0dGljZQ==\"\n\t}\n",
		connect(10, 3, "DiffuseColor") + connect(12, 10));
	ASSERT_TRUE(model.has_value());
	const std::vector<std::byte>& bytes = model->images.at(packed.baseColorMap).file;
	EXPECT_EQ(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()), "Lattice");
	EXPECT_EQ(files.size(), 1u);
}
