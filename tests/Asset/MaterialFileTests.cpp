#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Asset/MaterialFile.h"
#include "IO/ByteWriter.h"
#include "Logging/Logger.h"
#include "Logging/Sink/Sink.h"

// ADR-0029, section 4: the .lmaterial file.

namespace {
	using lattice::asset::decodeMaterialFile;
	using lattice::asset::encodeMaterialFile;
	using lattice::asset::kMaterialFileVersion;
	using lattice::asset::MaterialData;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Vec4;

	class ErrorSink final : public lattice::logging::Sink {
	public:
		explicit ErrorSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category category, std::string_view message, std::string_view) override
		{
			if (level == Level::Error && category == Category::Asset)
				_errors.emplace_back(message);
		}

	private:
		std::vector<std::string>& _errors;
	};

	class MaterialFile : public ::testing::Test {
	protected:
		void SetUp() override
		{
			lattice::Logger::getInstance().clearSinks();
			lattice::Logger::getInstance().addSink(std::make_unique<ErrorSink>(errors));
		}
		void TearDown() override { lattice::Logger::getInstance().clearSinks(); }

		// Refused, with one error that names the file and says what.
		void expectRefused(std::span<const std::byte> file, std::string_view what)
		{
			errors.clear();
			const std::string name = nextName();
			EXPECT_FALSE(decodeMaterialFile(file, name).has_value()) << what;
			ASSERT_EQ(errors.size(), 1u) << what;
			EXPECT_NE(errors[0].find(name), std::string::npos) << errors[0];
			EXPECT_NE(errors[0].find(what), std::string::npos) << errors[0];
		}

		// Another one each time: the logger does not write the same message twice in a row.
		std::string nextName() { return "Wood" + std::to_string(_nameCount++) + ".lmaterial"; }

		std::vector<std::string> errors;

	private:
		int _nameCount = 0;
	};

	// A leaf: every setting is another one than the default.
	MaterialData leaf()
	{
		MaterialData material;
		material.surface = "Foliage";
		material.twoSided = true;
		material.masked = true;
		material.alphaCutoff = 0.25f;
		material.values = { { "baseColor", Vec4(0.25f, 0.5f, 0.125f, 1.0f) }, { "roughness", 0.75f } };
		material.images = { { "baseColorMap", "Fern/Leaf.png", true }, { "normalMap", "Fern/LeafNormals.png", false } };
		return material;
	}

	// The start of a file, up to its values.
	lattice::io::ByteWriter startOfFile(std::string_view surface = "S", std::uint8_t twoSided = 0, std::uint8_t masked = 0)
	{
		lattice::io::ByteWriter out;
		for (const char letter : { 'L', 'T', 'M', 'A' })
			out.writeU8(static_cast<std::uint8_t>(letter));
		out.writeU32(kMaterialFileVersion);
		out.writeName(surface);
		out.writeU8(twoSided);
		out.writeU8(masked);
		out.writeFloat(0.5f);
		return out;
	}
}

TEST_F(MaterialFile, IsReadBack)
{
	const std::optional<MaterialData> read = decodeMaterialFile(encodeMaterialFile(leaf()), "Leaf.lmaterial");
	ASSERT_TRUE(read.has_value());
	EXPECT_EQ(*read, leaf());
	EXPECT_TRUE(errors.empty());
}

TEST_F(MaterialFile, AMaterialWithoutValuesIsAFileToo)
{
	const std::optional<MaterialData> read = decodeMaterialFile(encodeMaterialFile(MaterialData{}), "Plain.lmaterial");
	ASSERT_TRUE(read.has_value());
	EXPECT_EQ(read->surface, "Standard");
	EXPECT_EQ(*read, MaterialData{});
}

// Files exist: a change here needs another version.
TEST_F(MaterialFile, TheLayoutDoesNotChange)
{
	lattice::io::ByteWriter expected = startOfFile("Foliage", 1, 0);
	expected.writeU32(1);	// values
	expected.writeName("roughness");
	expected.writeU8(4);	// a float
	expected.writeU32(4);	// of 4 bytes
	expected.writeFloat(0.75f);
	expected.writeU32(1);	// images
	expected.writeName("normalMap");
	expected.writeName("Leaf.png");
	expected.writeU8(1);

	MaterialData material;
	material.surface = "Foliage";
	material.twoSided = true;
	material.values = { { "roughness", 0.75f } };
	material.images = { { "normalMap", "Leaf.png", true } };
	EXPECT_EQ(encodeMaterialFile(material), expected.take());
}

TEST_F(MaterialFile, AnotherKindOfFileIsRefused)
{
	std::vector<std::byte> file = encodeMaterialFile(leaf());
	ASSERT_GT(file.size(), 8u);
	file[3] = std::byte{ 'O' };	// a .lmotif
	expectRefused(file, "is not a material file");
	file = encodeMaterialFile(leaf());
	file[4] = std::byte{ 9 };
	expectRefused(file, "has version 9");
	expectRefused({}, "is not a material file");
}

TEST_F(MaterialFile, AFileCutAnywhereIsRefused)
{
	const std::vector<std::byte> file = encodeMaterialFile(leaf());
	ASSERT_FALSE(file.empty());
	for (std::size_t size = 0; size < file.size(); ++size) {
		errors.clear();
		EXPECT_FALSE(decodeMaterialFile(std::span(file).first(size), nextName()).has_value()) << size;
		EXPECT_EQ(errors.size(), 1u) << size;
	}
}

TEST_F(MaterialFile, BytesAfterTheEndAreRefused)
{
	std::vector<std::byte> file = encodeMaterialFile(leaf());
	file.push_back(std::byte{ 0 });
	expectRefused(file, "1 bytes after its end");
}

TEST_F(MaterialFile, AMaterialNeedsASurface)
{
	MaterialData material = leaf();
	material.surface.clear();
	expectRefused(encodeMaterialFile(material), "has no surface");
}

TEST_F(MaterialFile, ABoolIsZeroOrOne)
{
	lattice::io::ByteWriter twoSided = startOfFile("S", 2, 0);
	twoSided.writeU32(0);
	twoSided.writeU32(0);
	expectRefused(twoSided.take(), "neither 0 nor 1");
	lattice::io::ByteWriter masked = startOfFile("S", 0, 255);
	masked.writeU32(0);
	masked.writeU32(0);
	expectRefused(masked.take(), "neither 0 nor 1");
	std::vector<std::byte> image = encodeMaterialFile(leaf());
	ASSERT_FALSE(image.empty());
	image.back() = std::byte{ 2 };
	expectRefused(image, "neither 0 nor 1");
}

// It must stop at the end of the file, and not after four billion turns.
TEST_F(MaterialFile, ACountThatLiesIsRefused)
{
	lattice::io::ByteWriter values = startOfFile();
	values.writeU32(0xFFFFFFFF);
	expectRefused(values.take(), "ends in the middle");
	lattice::io::ByteWriter images = startOfFile();
	images.writeU32(0);
	images.writeU32(0xFFFFFFFF);
	expectRefused(images.take(), "ends in the middle");
}

TEST_F(MaterialFile, AValueOfAnUnknownTypeIsLeftOut)
{
	lattice::io::ByteWriter out = startOfFile();
	out.writeU32(2);
	out.writeName("future");
	out.writeU8(200);
	out.writeU32(3);
	for (int i = 0; i < 3; ++i)
		out.writeU8(7);
	out.writeName("roughness");
	out.writeU8(4);
	out.writeU32(4);
	out.writeFloat(0.75f);
	out.writeU32(0);
	const std::optional<MaterialData> read = decodeMaterialFile(out.take(), "Future.lmaterial");
	ASSERT_TRUE(read.has_value());
	ASSERT_EQ(read->values.size(), 1u);
	EXPECT_EQ(read->values[0].name, "roughness");
	EXPECT_TRUE(errors.empty());
}

TEST_F(MaterialFile, IsSavedAndLoaded)
{
	const std::filesystem::path path = std::filesystem::path(::testing::TempDir()) / "Leaf.lmaterial";
	ASSERT_TRUE(lattice::asset::saveMaterialFile(path, leaf()));
	const std::optional<MaterialData> read = lattice::asset::loadMaterialFile(path);
	std::filesystem::remove(path);
	ASSERT_TRUE(read.has_value());
	EXPECT_EQ(*read, leaf());
	EXPECT_TRUE(errors.empty());
}

TEST_F(MaterialFile, AFileThatCannotBeUsedIsOneError)
{
	const std::filesystem::path missing = std::filesystem::path(::testing::TempDir()) / "no such folder" / "Gone.lmaterial";
	EXPECT_FALSE(lattice::asset::loadMaterialFile(missing).has_value());
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Gone.lmaterial"), std::string::npos);
	EXPECT_FALSE(lattice::asset::saveMaterialFile(missing, leaf()));
	ASSERT_EQ(errors.size(), 2u);
	EXPECT_NE(errors[1].find("Gone.lmaterial"), std::string::npos);
}
