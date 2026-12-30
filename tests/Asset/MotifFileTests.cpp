#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Asset/MotifFile.h"
#include "IO/ByteReader.h"
#include "Logging/Logger.h"

// ADR-0026, section 8: the .lmotif file, in memory.

namespace {
	using lattice::Logger;
	using lattice::asset::MotifData;
	using lattice::asset::MotifMesh;
	using lattice::asset::MotifMaterial;
	using lattice::asset::MotifNode;
	using lattice::asset::MotifPart;
	using lattice::asset::MotifTexture;
	using lattice::asset::decodeMotifFile;
	using lattice::asset::encodeMotifFile;
	using lattice::asset::kMotifFileVersion;
	using lattice::asset::kNoIndex;
	using lattice::io::ByteReader;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Quat;
	using lattice::math::Vec2;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::MeshData;
	using lattice::renderer::Vertex;
	using lattice::rhi::Format;

	// Each byte tells its place.
	std::vector<std::byte> blocks(std::size_t count, int first)
	{
		std::vector<std::byte> bytes(count * 16);
		for (std::size_t i = 0; i < bytes.size(); ++i)
			bytes[i] = static_cast<std::byte>((first + static_cast<int>(i)) & 0xFF);
		return bytes;
	}

	void expectFloats(ByteReader& reader, const std::vector<float>& expected)
	{
		for (std::size_t i = 0; i < expected.size(); ++i)
			EXPECT_EQ(reader.readFloat(), expected[i]) << "float " << i;
	}

	// The fields every file starts with.
	void expectHeader(ByteReader& reader, std::uint32_t nodes, std::uint32_t meshes, std::uint32_t materials = 0, std::uint32_t textures = 0)
	{
		for (const char c : { 'L', 'T', 'M', 'O' })
			EXPECT_EQ(reader.readU8(), static_cast<std::uint8_t>(c));
		EXPECT_EQ(reader.readU32(), kMotifFileVersion);
		EXPECT_EQ(reader.readU32(), nodes);
		EXPECT_EQ(reader.readU32(), meshes);
		EXPECT_EQ(reader.readU32(), materials);
		EXPECT_EQ(reader.readU32(), textures);
	}

	void expectEnd(const ByteReader& reader)
	{
		EXPECT_FALSE(reader.isPastEnd());
		EXPECT_EQ(reader.remaining(), 0u);
	}

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category category, std::string_view msg, std::string_view) override
		{
			if (category == Category::Asset && level >= Level::Error)
				_errors.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
	};

	// The Asset errors logged during a test.
	class MotifFileDecoding : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));
		}

		void TearDown() override
		{
			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		static Vertex vertex(float first)
		{
			return { Vec3(first, first + 1.0f, first + 2.0f), Vec3(first + 3.0f, first + 4.0f, first + 5.0f), Vec2(first + 6.0f, first + 7.0f),
				Vec4(first + 8.0f, first + 9.0f, first + 10.0f, -1.0f) };
		}

		// A car with two wheels that show the same mesh, and a body of two parts.
		static MotifData car()
		{
			MeshData body;
			body.vertices = { vertex(0.0f), vertex(20.0f), vertex(40.0f), vertex(60.0f) };
			body.indices = { 0, 1, 2, 0, 2, 3 };
			MeshData window;
			window.vertices = { vertex(100.0f), vertex(120.0f), vertex(140.0f) };
			window.indices = { 2, 1, 0 };
			MotifData motif;
			motif.meshes = { { "Body", { { body, 1 }, { window, 0 } } }, { "Wheel", { { window } } } };
			motif.nodes = {
				{ .name = "Car", .mesh = 0 },
				{ .name = "Left", .parent = 0, .mesh = 1, .position = Vec3(-1.0f, 0.5f, 2.0f), .rotation = Quat(0.0f, 1.0f, 0.0f, 0.0f), .scale = Vec3(-1.0f, 1.0f, 2.0f) },
				{ .name = "Right", .parent = 0, .mesh = 1, .position = Vec3(1.0f, 0.5f, 2.0f) },
				{ .name = "", .parent = 2 },
			};
			motif.materials = {
				{ .name = "Glass", .baseColor = Vec4(0.1f, 0.2f, 0.3f, 0.4f), .roughness = 0.0f },
				{ .name = "Paint", .emissive = Vec3(1.0f, 2.0f, 3.0f), .metallic = 1.0f, .baseColorMap = 0, .normalMap = 1, .ormMap = 0, .twoSided = true, .masked = true, .alphaCutoff = 0.75f },
			};
			motif.textures = {
				{ "Paint", 0x0123456789ABCDEF, Format::BC7UnormSrgb, 8, 4, { blocks(2, 0), blocks(1, 50), blocks(1, 90), blocks(1, 130) } },
				{ "Relief", 7, Format::BC5Unorm, 4, 4, { blocks(1, 200) } },	// the levels can stop early
			};
			return motif;
		}

		// Refused, with one error that names the file and says what.
		void expectRefused(const std::vector<std::byte>& file, std::string_view sourceName, std::string_view what)
		{
			errors.clear();
			EXPECT_FALSE(decodeMotifFile(file, sourceName).has_value());
			ASSERT_EQ(errors.size(), 1u);
			EXPECT_NE(errors[0].find(sourceName), std::string::npos) << errors[0];
			EXPECT_NE(errors[0].find(what), std::string::npos) << errors[0];
		}

		// Writes a u32 over the ones at offset, low byte first.
		static void setU32(std::vector<std::byte>& file, std::size_t offset, std::uint32_t value)
		{
			for (std::size_t i = 0; i < 4; ++i)
				file[offset + i] = static_cast<std::byte>((value >> (8 * i)) & 0xFF);
		}

		std::vector<std::string> errors;
	private:
		Level _previousLevel{ Level::Info };
	};
}

TEST(MotifFile, ANodeIsAtTheTopAndShowsNothingByDefault)
{
	const MotifNode node;
	EXPECT_TRUE(node.name.empty());
	EXPECT_EQ(node.parent, kNoIndex);
	EXPECT_EQ(node.mesh, kNoIndex);
	EXPECT_EQ(node.position, Vec3(0.0f, 0.0f, 0.0f));
	EXPECT_EQ(node.rotation, Quat(0.0f, 0.0f, 0.0f, 1.0f));
	EXPECT_EQ(node.scale, Vec3(1.0f, 1.0f, 1.0f));	// at 0, the object would be invisible

	const MotifData motif;
	EXPECT_TRUE(motif.nodes.empty());
	EXPECT_TRUE(motif.meshes.empty());
}

// --- Encoding ---
// Every field is read by hand, in the order of the table of MotifFile.h, and nothing may be left. All the
// values are different: two fields swapped would be seen.

TEST(MotifFile, AnEmptyMotifIsOnlyAHeader)
{
	const std::vector<std::byte> bytes = encodeMotifFile({});
	EXPECT_EQ(bytes.size(), 24u);
	ByteReader reader{ bytes };
	expectHeader(reader, 0, 0);
	expectEnd(reader);
}

TEST(MotifFile, TheNodesAreWrittenInOrder)
{
	MotifData motif;
	motif.nodes.push_back({ .name = "Car" });
	motif.nodes.push_back({ .name = "Wheel", .parent = 0, .mesh = 7, .position = Vec3(1.0f, 2.0f, 3.0f),
		.rotation = Quat(4.0f, 5.0f, 6.0f, 8.0f), .scale = Vec3(9.0f, 10.0f, 11.0f) });
	const std::vector<std::byte> bytes = encodeMotifFile(motif);
	EXPECT_EQ(bytes.size(), 24u + (2 + 3 + 48) + (2 + 5 + 48));

	ByteReader reader{ bytes };
	expectHeader(reader, 2, 0);
	EXPECT_EQ(reader.readName(), "Car");
	EXPECT_EQ(reader.readU32(), kNoIndex);
	EXPECT_EQ(reader.readU32(), kNoIndex);
	expectFloats(reader, { 0, 0, 0, 0, 0, 0, 1, 1, 1, 1 });
	EXPECT_EQ(reader.readName(), "Wheel");
	EXPECT_EQ(reader.readU32(), 0u);
	EXPECT_EQ(reader.readU32(), 7u);
	expectFloats(reader, { 1, 2, 3, 4, 5, 6, 8, 9, 10, 11 });
	expectEnd(reader);
}

TEST(MotifFile, TheMeshesAreWrittenPartByPart)
{
	MeshData body;
	body.vertices.push_back({ Vec3(1.0f, 2.0f, 3.0f), Vec3(4.0f, 5.0f, 6.0f), Vec2(7.0f, 8.0f), Vec4(9.0f, 10.0f, 11.0f, -1.0f) });
	body.vertices.push_back({ Vec3(12.0f, 13.0f, 14.0f), Vec3(15.0f, 16.0f, 17.0f), Vec2(18.0f, 19.0f), Vec4(20.0f, 21.0f, 22.0f, 1.0f) });
	body.indices = { 0, 1, 70000 };	// more than 16 bits
	MeshData window;
	window.vertices.push_back({ Vec3(23.0f, 24.0f, 25.0f), Vec3(26.0f, 27.0f, 28.0f), Vec2(29.0f, 30.0f), {} });
	MotifData motif;
	motif.meshes.push_back({ "Body", { { body, 9 }, { window } } });
	motif.meshes.push_back({ "Nothing", {} });
	const std::vector<std::byte> bytes = encodeMotifFile(motif);

	ByteReader reader{ bytes };
	expectHeader(reader, 0, 2);
	EXPECT_EQ(reader.readName(), "Body");
	EXPECT_EQ(reader.readU32(), 2u);	// parts
	EXPECT_EQ(reader.readU32(), 9u);	// the material
	EXPECT_EQ(reader.readU32(), 2u);	// vertices, then indices
	EXPECT_EQ(reader.readU32(), 3u);
	expectFloats(reader, { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, -1 });
	expectFloats(reader, { 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 1 });
	EXPECT_EQ(reader.readU32(), 0u);
	EXPECT_EQ(reader.readU32(), 1u);
	EXPECT_EQ(reader.readU32(), 70000u);
	EXPECT_EQ(reader.readU32(), kNoIndex);
	EXPECT_EQ(reader.readU32(), 1u);
	EXPECT_EQ(reader.readU32(), 0u);
	expectFloats(reader, { 23, 24, 25, 26, 27, 28, 29, 30, 0, 0, 0, 0 });
	EXPECT_EQ(reader.readName(), "Nothing");
	EXPECT_EQ(reader.readU32(), 0u);
	expectEnd(reader);
}

TEST(MotifFile, TheMaterialsAndTheTexturesAreWrittenLast)
{
	MotifData motif;
	motif.materials.push_back({ .name = "Paint", .baseColor = Vec4(1.0f, 2.0f, 3.0f, 4.0f), .emissive = Vec3(5.0f, 6.0f, 7.0f), .metallic = 8.0f, .roughness = 9.0f,
		.baseColorMap = 10, .normalMap = 11, .ormMap = 12, .emissiveMap = 13, .twoSided = true, .masked = true, .alphaCutoff = 0.25f });
	motif.materials.push_back({ .name = "Plain" });
	motif.materials.push_back({ .name = "Leaf", .masked = true });
	motif.textures.push_back({ "Wood", 0x0123456789ABCDEF, Format::BC7Unorm, 8, 4, { blocks(2, 3), blocks(1, 70) } });
	const std::vector<std::byte> bytes = encodeMotifFile(motif);

	ByteReader reader{ bytes };
	expectHeader(reader, 0, 0, 3, 1);
	EXPECT_EQ(reader.readName(), "Paint");
	expectFloats(reader, { 1, 2, 3, 4, 5, 6, 7, 8, 9 });
	for (const std::uint32_t map : { 10u, 11u, 12u, 13u })
		EXPECT_EQ(reader.readU32(), map);
	expectFloats(reader, { 0.25f });
	EXPECT_EQ(reader.readU32(), 3u);	// two-sided and masked
	EXPECT_EQ(reader.readName(), "Plain");
	expectFloats(reader, { 1, 1, 1, 1, 0, 0, 0, 0, 0.5f });
	for (int i = 0; i < 4; ++i)
		EXPECT_EQ(reader.readU32(), kNoIndex);
	expectFloats(reader, { 0.5f });
	EXPECT_EQ(reader.readU32(), 0u);
	EXPECT_EQ(reader.readName(), "Leaf");
	expectFloats(reader, { 1, 1, 1, 1, 0, 0, 0, 0, 0.5f });
	for (int i = 0; i < 4; ++i)
		EXPECT_EQ(reader.readU32(), kNoIndex);
	expectFloats(reader, { 0.5f });
	EXPECT_EQ(reader.readU32(), 2u);	// masked
	EXPECT_EQ(reader.readName(), "Wood");
	EXPECT_EQ(reader.readU64(), 0x0123456789ABCDEFu);
	EXPECT_EQ(reader.readU32(), 12u);	// BC7Unorm: the number of a format never changes
	EXPECT_EQ(reader.readU32(), 8u);
	EXPECT_EQ(reader.readU32(), 4u);
	EXPECT_EQ(reader.readU32(), 2u);
	for (const std::vector<std::byte>& level : motif.textures[0].levels)
		for (const std::byte expected : level)
			EXPECT_EQ(reader.readU8(), std::to_integer<std::uint8_t>(expected));
	expectEnd(reader);
}

// --- Decoding ---

TEST_F(MotifFileDecoding, GivesBackWhatWasEncoded)
{
	const MotifData expected = car();
	const std::vector<std::byte> file = encodeMotifFile(expected);
	const std::optional<MotifData> motif = decodeMotifFile(file, "Car.lmotif");
	ASSERT_TRUE(motif.has_value());
	EXPECT_TRUE(errors.empty());

	ASSERT_EQ(motif->nodes.size(), expected.nodes.size());
	for (std::size_t i = 0; i < expected.nodes.size(); ++i) {
		SCOPED_TRACE(testing::Message() << "node " << i);
		EXPECT_EQ(motif->nodes[i].name, expected.nodes[i].name);
		EXPECT_EQ(motif->nodes[i].parent, expected.nodes[i].parent);
		EXPECT_EQ(motif->nodes[i].mesh, expected.nodes[i].mesh);
		EXPECT_EQ(motif->nodes[i].position, expected.nodes[i].position);
		EXPECT_EQ(motif->nodes[i].rotation, expected.nodes[i].rotation);
		EXPECT_EQ(motif->nodes[i].scale, expected.nodes[i].scale);
	}
	ASSERT_EQ(motif->meshes.size(), expected.meshes.size());
	for (std::size_t i = 0; i < expected.meshes.size(); ++i) {
		EXPECT_EQ(motif->meshes[i].name, expected.meshes[i].name);
		ASSERT_EQ(motif->meshes[i].parts.size(), expected.meshes[i].parts.size());
		for (std::size_t j = 0; j < expected.meshes[i].parts.size(); ++j) {
			SCOPED_TRACE(testing::Message() << "mesh " << i << ", part " << j);
			EXPECT_EQ(motif->meshes[i].parts[j].material, expected.meshes[i].parts[j].material);
			const MeshData& part = motif->meshes[i].parts[j].triangles;
			const MeshData& other = expected.meshes[i].parts[j].triangles;
			EXPECT_EQ(part.indices, other.indices);
			ASSERT_EQ(part.vertices.size(), other.vertices.size());
			for (std::size_t k = 0; k < other.vertices.size(); ++k) {
				EXPECT_EQ(part.vertices[k].position, other.vertices[k].position);
				EXPECT_EQ(part.vertices[k].normal, other.vertices[k].normal);
				EXPECT_EQ(part.vertices[k].uv, other.vertices[k].uv);
				EXPECT_EQ(part.vertices[k].tangent, other.vertices[k].tangent);
			}
		}
	}
	ASSERT_EQ(motif->materials.size(), 2u);
	EXPECT_EQ(motif->materials[1].name, "Paint");
	EXPECT_EQ(motif->materials[1].normalMap, 1u);
	EXPECT_EQ(motif->materials[1].emissiveMap, kNoIndex);
	EXPECT_TRUE(motif->materials[1].twoSided);
	EXPECT_FALSE(motif->materials[0].twoSided);
	EXPECT_TRUE(motif->materials[1].masked);
	EXPECT_EQ(motif->materials[1].alphaCutoff, 0.75f);
	EXPECT_FALSE(motif->materials[0].masked);
	ASSERT_EQ(motif->textures.size(), 2u);
	EXPECT_EQ(motif->textures[0].format, Format::BC7UnormSrgb);
	EXPECT_EQ(motif->textures[0].hash, expected.textures[0].hash);
	EXPECT_EQ(motif->textures[0].levels, expected.textures[0].levels);
	EXPECT_EQ(encodeMotifFile(*motif), file);	// all the rest
}

TEST_F(MotifFileDecoding, AnEmptyMotifIsValid)
{
	const std::optional<MotifData> motif = decodeMotifFile(encodeMotifFile({}), "Empty.lmotif");
	ASSERT_TRUE(motif.has_value());
	EXPECT_TRUE(motif->nodes.empty());
	EXPECT_TRUE(motif->meshes.empty());
	EXPECT_TRUE(errors.empty());
}

TEST_F(MotifFileDecoding, AnotherKindOfFileOrVersionIsRefused)
{
	std::vector<std::byte> file = encodeMotifFile(car());
	file[2] = std::byte{ 'S' };
	expectRefused(file, "Magic.lmotif", "not a motif file");

	file = encodeMotifFile(car());
	setU32(file, 4, kMotifFileVersion + 1);
	expectRefused(file, "Version.lmotif", "build the project again");
}

TEST_F(MotifFileDecoding, AFileCutAnywhereIsRefused)
{
	const std::vector<std::byte> file = encodeMotifFile(car());
	for (std::size_t size = 0; size < file.size(); ++size) {
		errors.clear();
		const std::vector<std::byte> cut(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(size));
		EXPECT_FALSE(decodeMotifFile(cut, "Cut" + std::to_string(size)).has_value()) << size;
		EXPECT_EQ(errors.size(), 1u) << size;
	}
}

TEST_F(MotifFileDecoding, BytesAfterTheEndAreRefused)
{
	std::vector<std::byte> file = encodeMotifFile(car());
	file.push_back(std::byte{ 0 });
	expectRefused(file, "Long.lmotif", "1 bytes after its end");
}

TEST_F(MotifFileDecoding, AParentMustBeBeforeItsChild)
{
	for (const std::uint32_t parent : { 1u, 2u, 100u }) {	// itself, after it, nowhere
		MotifData motif = car();
		motif.nodes[1].parent = parent;
		expectRefused(encodeMotifFile(motif), "Parent" + std::to_string(parent), "node 1 (Left)");
	}
}

TEST_F(MotifFileDecoding, AMeshOrAVertexMustExist)
{
	MotifData motif = car();
	motif.nodes[2].mesh = 2;
	expectRefused(encodeMotifFile(motif), "Mesh.lmotif", "node 2 (Right) shows mesh 2");

	motif = car();
	motif.meshes[0].parts[1].triangles.indices[1] = 3;
	expectRefused(encodeMotifFile(motif), "Vertex.lmotif", "part 1 of mesh Body uses vertex 3");

	motif = car();
	motif.meshes[1].parts[0].triangles.indices.pop_back();
	expectRefused(encodeMotifFile(motif), "Triangles.lmotif", "whole triangles");
}

TEST_F(MotifFileDecoding, AMaterialOrATextureMustExist)
{
	MotifData motif = car();
	motif.meshes[1].parts[0].material = 2;
	expectRefused(encodeMotifFile(motif), "Material.lmotif", "part 0 of mesh Wheel has material 2");
	int number = 0;	// the log says the same thing only once in a row
	for (std::uint32_t MotifMaterial::* map : { &MotifMaterial::baseColorMap, &MotifMaterial::normalMap, &MotifMaterial::ormMap, &MotifMaterial::emissiveMap }) {
		motif = car();
		motif.materials[0].*map = 2;
		expectRefused(encodeMotifFile(motif), "Texture" + std::to_string(++number), "material 0 (Glass) uses texture 2");
	}
}

TEST_F(MotifFileDecoding, AnUnknownFlagIsRefused)
{
	MotifData motif;
	motif.materials = { { .name = "Wood" } };
	std::vector<std::byte> file = encodeMotifFile(motif);
	setU32(file, file.size() - 4, 4);
	expectRefused(file, "Flags.lmotif", "material 0 (Wood) has flags 4");
}

TEST_F(MotifFileDecoding, ATextureTheGpuWouldRefuseIsRefused)
{
	const auto expectTextureRefused = [this](const MotifTexture& texture) {
		MotifData motif;
		motif.textures = { texture };
		expectRefused(encodeMotifFile(motif), "Texture.lmotif", "texture 0 (Wood)");
	};
	expectTextureRefused({ "Wood", 0, Format::RGBA8Unorm, 4, 4, { blocks(4, 0) } });
	expectTextureRefused({ "Wood", 0, static_cast<Format>(200), 4, 4, { blocks(1, 0) } });
	expectTextureRefused({ "Wood", 0, Format::BC7Unorm, 6, 4, { blocks(2, 0) } });
	expectTextureRefused({ "Wood", 0, Format::BC7Unorm, 4, 0, { blocks(1, 0) } });
	expectTextureRefused({ "Wood", 0, Format::BC7Unorm, 16388, 4, { blocks(4097, 0) } });
	expectTextureRefused({ "Wood", 0, Format::BC7Unorm, 4, 4, {} });
	expectTextureRefused({ "Wood", 0, Format::BC7Unorm, 4, 4, { blocks(1, 0), blocks(1, 0), blocks(1, 0), blocks(1, 0) } });	// 4, 2, 1, and then?
}

TEST_F(MotifFileDecoding, HugeCountsDoNotTakeTheMemory)
{
	constexpr std::uint32_t kHuge = 0xFFFFFFFF;
	std::vector<std::byte> file = encodeMotifFile({});
	setU32(file, 8, kHuge);
	expectRefused(file, "Nodes.lmotif", "nodes it announces");
	file = encodeMotifFile({});
	setU32(file, 12, kHuge);
	expectRefused(file, "Meshes.lmotif", "meshes it announces");

	file = encodeMotifFile({});
	setU32(file, 16, kHuge);
	expectRefused(file, "Materials.lmotif", "materials it announces");
	file = encodeMotifFile({});
	setU32(file, 20, kHuge);
	expectRefused(file, "Textures.lmotif", "textures it announces");

	// After the header: a name of 0 bytes, the parts, then the material, the vertices and the indices of the first one.
	MotifData motif;
	motif.meshes.push_back({ "", { MotifPart{} } });
	for (const std::size_t offset : { 26, 34, 38 }) {
		file = encodeMotifFile(motif);
		setU32(file, offset, kHuge);
		expectRefused(file, "Huge" + std::to_string(offset), "ends in the middle");
	}
	// 48 x 0x55555555 + 4 x 4 is 0 on 32 bits.
	file = encodeMotifFile(motif);
	setU32(file, 34, 0x55555555);
	setU32(file, 38, 4);
	expectRefused(file, "Overflow.lmotif", "ends in the middle");
}

TEST_F(MotifFileDecoding, AWrongByteNeverGivesAWrongIndex)
{
	// Whatever the byte: refused, or every index points to something.
	const std::vector<std::byte> file = encodeMotifFile(car());
	Logger::getInstance().clearSinks();
	int accepted = 0;
	for (std::size_t i = 0; i < file.size(); ++i)
		for (const int value : { 0, 1, 3, 0x7F, 0xFF }) {
			std::vector<std::byte> wrong = file;
			wrong[i] = static_cast<std::byte>(value);
			const std::optional<MotifData> motif = decodeMotifFile(wrong, "Wrong.lmotif");
			if (!motif)
				continue;
			++accepted;
			for (std::size_t n = 0; n < motif->nodes.size(); ++n) {
				EXPECT_TRUE(motif->nodes[n].parent == kNoIndex || motif->nodes[n].parent < n);
				EXPECT_TRUE(motif->nodes[n].mesh == kNoIndex || motif->nodes[n].mesh < motif->meshes.size());
			}
			for (const MotifMesh& mesh : motif->meshes)
				for (const MotifPart& part : mesh.parts) {
					EXPECT_TRUE(part.material == kNoIndex || part.material < motif->materials.size());
					for (const std::uint32_t index : part.triangles.indices)
						EXPECT_LT(index, part.triangles.vertices.size());
				}
			for (const MotifMaterial& material : motif->materials)
				for (const std::uint32_t map : { material.baseColorMap, material.normalMap, material.ormMap, material.emissiveMap })
					EXPECT_TRUE(map == kNoIndex || map < motif->textures.size());
		}
	EXPECT_GT(accepted, 100);	// a wrong coordinate is still a coordinate
}
