#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "AssetTool/ImageCompression.h"
#include "AssetTool/ImagePreparation.h"
#include "AssetTool/MaterialConverter.h"
#include "Image/Image.h"

// ADR-0026, sections 5 and 6: from the materials of a file to the ones of a motif. The textures are compared
// with the compressed form of the image they should hold.

namespace {
	using lattice::asset::MotifData;
	using lattice::asset::MotifMaterial;
	using lattice::asset::MotifTexture;
	using lattice::asset::kNoIndex;
	using lattice::assettool::ImageContent;
	using lattice::assettool::Report;
	using lattice::assettool::SourceImage;
	using lattice::assettool::SourceMaterial;
	using lattice::assettool::SourceModel;
	using lattice::assettool::convertMaterials;
	using lattice::image::ColorSpace;
	using lattice::image::Image;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::rhi::Format;

	using Pixel = std::array<int, 4>;
	using Painter = std::function<Pixel(std::uint32_t, std::uint32_t)>;

	Image paint(std::uint32_t width, std::uint32_t height, ColorSpace colorSpace, const Painter& pixel)
	{
		Image image{ width, height, colorSpace, {} };
		std::vector<std::byte>& pixels = image.levels.emplace_back();
		for (std::uint32_t y = 0; y < height; ++y)
			for (std::uint32_t x = 0; x < width; ++x)
				for (const int channel : pixel(x, y))
					pixels.push_back(static_cast<std::byte>(channel));
		return image;
	}

	// The same in a file: a TGA without compression, the simplest one to write.
	SourceImage file(std::string name, std::uint32_t width, std::uint32_t height, const Painter& pixel)
	{
		SourceImage image{ std::move(name), {} };
		for (const std::uint32_t value : { 0u, 0u, 2u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, width & 0xFF, width >> 8, height & 0xFF, height >> 8, 32u, 0x28u })
			image.file.push_back(static_cast<std::byte>(value));
		for (std::uint32_t y = 0; y < height; ++y)
			for (std::uint32_t x = 0; x < width; ++x) {
				const Pixel color = pixel(x, y);
				for (const int channel : { color[2], color[1], color[0], color[3] })
					image.file.push_back(static_cast<std::byte>(channel));
			}
		return image;
	}

	Pixel slopes(std::uint32_t x, std::uint32_t y) { return { static_cast<int>(20 + x * 25), static_cast<int>(10 + y * 30), static_cast<int>(200 - x * 9 - y * 5), 255 }; }

	std::uint64_t hashOf(const Image& image, ImageContent content = ImageContent::Values)
	{
		return lattice::assettool::compressImage(lattice::assettool::prepareImage(image, { .content = content }), content).hash;
	}

	// One mesh, with one part per material of the list.
	MotifData motifWith(const std::vector<std::uint32_t>& materials)
	{
		MotifData motif;
		motif.meshes.emplace_back();
		for (const std::uint32_t material : materials)
			motif.meshes[0].parts.push_back({ {}, material });
		return motif;
	}

	class MaterialConverter : public ::testing::Test {
	protected:
		// The motif of the only material of model.
		MotifData convert(const SourceModel& model)
		{
			report = {};
			MotifData motif = motifWith({ 0 });
			EXPECT_TRUE(convertMaterials(model, false, motif, report)) << report.error;
			return motif;
		}

		Report report;
	};
}

TEST_F(MaterialConverter, OnlyWhatIsUsedIsKept)
{
	SourceModel model;
	model.materials.resize(4);
	model.materials[0].name = "Unused";
	model.materials[1] = { .name = "Paint", .baseColor = Vec4(0.1f, 0.2f, 0.3f, 0.4f), .emissive = Vec3(5.0f, 6.0f, 7.0f), .metallic = 0.8f, .roughness = 0.9f, .twoSided = true, .masked = true, .alphaCutoff = 0.3f };
	model.materials[3].name = std::string(70000, 'x');	// longer than a .lmotif file can say
	model.materials[0].baseColorMap = 0;
	model.images.push_back({ "Damaged", {} });	// never read
	MotifData motif = motifWith({ 3, kNoIndex, 1, 3 });
	ASSERT_TRUE(convertMaterials(model, false, motif, report)) << report.error;

	ASSERT_EQ(motif.materials.size(), 2u);
	const auto& parts = motif.meshes[0].parts;
	EXPECT_EQ(parts[0].material, 0u);
	EXPECT_EQ(parts[1].material, kNoIndex);
	EXPECT_EQ(parts[2].material, 1u);
	EXPECT_EQ(parts[3].material, 0u);
	EXPECT_EQ(motif.materials[0].name.size(), 65535u);
	const MotifMaterial& paint = motif.materials[1];
	EXPECT_EQ(paint.name, "Paint");
	EXPECT_EQ(paint.baseColor, Vec4(0.1f, 0.2f, 0.3f, 0.4f));
	EXPECT_EQ(paint.emissive, Vec3(5.0f, 6.0f, 7.0f));
	EXPECT_EQ(paint.metallic, 0.8f);
	EXPECT_EQ(paint.roughness, 0.9f);
	EXPECT_TRUE(paint.twoSided);
	EXPECT_FALSE(motif.materials[0].twoSided);
	EXPECT_TRUE(paint.masked);
	EXPECT_EQ(paint.alphaCutoff, 0.3f);
	EXPECT_FALSE(motif.materials[0].masked);
	for (const std::uint32_t map : { paint.baseColorMap, paint.normalMap, paint.ormMap, paint.emissiveMap })
		EXPECT_EQ(map, kNoIndex);
	EXPECT_TRUE(motif.textures.empty());
	EXPECT_TRUE(report.warnings.empty());
}

TEST_F(MaterialConverter, EachImageGetsTheFormatOfItsUse)
{
	SourceModel model;
	model.images = { file("Wood", 8, 8, slopes) };
	model.materials = { { .baseColorMap = 0, .emissiveMap = 0, .normalMap = 0, .metallicRoughnessMap = 0 } };
	const MotifData motif = convert(model);
	const MotifMaterial& material = motif.materials.at(0);
	EXPECT_EQ(material.emissiveMap, material.baseColorMap);	// both are colours: one texture
	ASSERT_EQ(motif.textures.size(), 3u);
	const MotifTexture& color = motif.textures.at(material.baseColorMap);
	EXPECT_EQ(color.name, "Wood");
	EXPECT_EQ(color.format, Format::BC7UnormSrgb);
	EXPECT_EQ(color.hash, hashOf(paint(8, 8, ColorSpace::Srgb, slopes)));
	EXPECT_EQ(color.levels.size(), 4u);
	EXPECT_EQ(motif.textures.at(material.normalMap).format, Format::BC5Unorm);
	EXPECT_EQ(motif.textures.at(material.normalMap).hash, hashOf(paint(8, 8, ColorSpace::Linear, slopes), ImageContent::Normals));
	EXPECT_EQ(motif.textures.at(material.ormMap).format, Format::BC7Unorm);
}

TEST_F(MaterialConverter, MaterialsShareTheirImages)
{
	SourceModel model;
	model.images = { file("Wood", 4, 4, slopes) };
	model.materials = { { .normalMap = 0 }, { .roughness = 1.0f, .normalMap = 0 }, { .normalMap = 0, .normalScale = 2.0f } };
	MotifData motif = motifWith({ 0, 1, 2 });
	ASSERT_TRUE(convertMaterials(model, false, motif, report)) << report.error;
	EXPECT_EQ(motif.textures.size(), 2u);
	EXPECT_EQ(motif.materials[0].normalMap, motif.materials[1].normalMap);
	EXPECT_NE(motif.materials[0].normalMap, motif.materials[2].normalMap);	// another relief
}

TEST_F(MaterialConverter, TheHolesKeepTheirSizeInTheDistance)
{
	const Painter leaves = [](std::uint32_t x, std::uint32_t y) { return Pixel{ 40, 160, 30, (x * 7 + y * 3) % 5 == 0 ? 255 : static_cast<int>(x * 6) }; };
	const auto hashWith = [&](std::optional<float> cutoff) {
		return lattice::assettool::compressImage(lattice::assettool::prepareImage(paint(16, 16, ColorSpace::Srgb, leaves), { .alphaCutoff = cutoff }), ImageContent::Values).hash;
	};
	ASSERT_NE(hashWith(0.4f), hashWith(std::nullopt));
	ASSERT_NE(hashWith(0.4f), hashWith(0.8f));

	SourceModel model;
	model.images = { file("Leaves", 16, 16, leaves) };
	model.materials = {
		{ .baseColorMap = 0, .emissiveMap = 0, .masked = true, .alphaCutoff = 0.4f },
		{ .baseColor = Vec4(1.0f, 1.0f, 1.0f, 0.5f), .baseColorMap = 0, .masked = true, .alphaCutoff = 0.4f },	// 0.8 in the image
		{ .baseColorMap = 0, .alphaCutoff = 0.4f },
		{ .baseColor = Vec4(1.0f, 1.0f, 1.0f, 0.0f), .baseColorMap = 0, .masked = true },	// nothing is visible
	};
	MotifData motif = motifWith({ 0, 1, 2, 3 });
	ASSERT_TRUE(convertMaterials(model, false, motif, report)) << report.error;
	const auto hashOfColor = [&](std::size_t material) { return motif.textures.at(motif.materials.at(material).baseColorMap).hash; };
	EXPECT_EQ(hashOfColor(0), hashWith(0.4f));
	EXPECT_EQ(hashOfColor(1), hashWith(0.8f));
	EXPECT_EQ(hashOfColor(2), hashWith(std::nullopt));
	EXPECT_EQ(hashOfColor(3), hashWith(std::nullopt));
	EXPECT_EQ(motif.materials[0].emissiveMap, motif.materials[2].baseColorMap);	// no holes in the light it gives out
	EXPECT_EQ(motif.textures.size(), 3u);
}

// --- Occlusion, roughness and metal ---

TEST_F(MaterialConverter, OcclusionRoughnessAndMetalGoIntoOneImage)
{
	SourceModel model;
	model.images = { file("Metal", 8, 8, slopes), file("Occlusion", 8, 8, [](auto x, auto) { return Pixel{ static_cast<int>(x * 30), 1, 2, 3 }; }) };
	const auto expectOrm = [&](const SourceMaterial& material, const Painter& expected) {
		model.materials = { material };
		const MotifData motif = convert(model);
		ASSERT_EQ(motif.textures.size(), 1u);
		EXPECT_EQ(motif.materials.at(0).ormMap, 0u);
		EXPECT_EQ(motif.textures[0].hash, hashOf(paint(8, 8, ColorSpace::Linear, expected)));
	};
	{
		SCOPED_TRACE("two images");
		expectOrm({ .metallicRoughnessMap = 0, .occlusionMap = 1 }, [](auto x, auto y) { const Pixel m = slopes(x, y); return Pixel{ static_cast<int>(x * 30), m[1], m[2], 255 }; });
	}
	{
		SCOPED_TRACE("one image for the three");
		expectOrm({ .metallicRoughnessMap = 0, .occlusionMap = 0 }, slopes);
	}
	{
		SCOPED_TRACE("no occlusion: the red of the file means nothing");
		expectOrm({ .metallicRoughnessMap = 0 }, [](auto x, auto y) { const Pixel m = slopes(x, y); return Pixel{ 255, m[1], m[2], 255 }; });
	}
	{
		SCOPED_TRACE("occlusion alone, at half its strength");
		expectOrm({ .occlusionMap = 1, .occlusionStrength = 0.5f }, [](auto x, auto) { return Pixel{ static_cast<int>(255.0f * (1.0f + (static_cast<float>(x) * 30.0f / 255.0f - 1.0f) * 0.5f) + 0.5f), 255, 255, 255 }; });
	}
}

// FBX and OBJ files have an image for each.
TEST_F(MaterialConverter, RoughnessAndMetalCanBeInTwoImages)
{
	SourceModel model;
	model.images = { file("Rough", 8, 8, [](std::uint32_t x, std::uint32_t) { return Pixel{ static_cast<int>(x * 30), 1, 2, 255 }; }),
		file("Metal", 4, 4, [](std::uint32_t, std::uint32_t) { return Pixel{ 70, 3, 4, 255 }; }), file("Both", 8, 8, slopes) };
	const auto expectOrm = [&](const SourceMaterial& material, const Painter& expected) {
		model.materials = { material };
		const MotifData motif = convert(model);
		ASSERT_EQ(motif.textures.size(), 1u);
		EXPECT_EQ(motif.textures[motif.materials.at(0).ormMap].hash, hashOf(paint(8, 8, ColorSpace::Linear, expected)));
	};
	expectOrm({ .roughnessMap = 0, .metallicMap = 1 }, [](std::uint32_t x, std::uint32_t) { return Pixel{ 255, static_cast<int>(x * 30), 70, 255 }; });
	expectOrm({ .roughnessMap = 0 }, [](std::uint32_t x, std::uint32_t) { return Pixel{ 255, static_cast<int>(x * 30), 255, 255 }; });
	expectOrm({ .metallicRoughnessMap = 2, .roughnessMap = 0 }, [](std::uint32_t x, std::uint32_t) { return Pixel{ 255, static_cast<int>(x * 30), 255, 255 }; });
	expectOrm({ .roughnessMap = 0, .metallicMap = 0, .occlusionMap = 0 }, [](std::uint32_t x, std::uint32_t) { const int v = static_cast<int>(x * 30); return Pixel{ v, v, v, 255 }; });
}

TEST_F(MaterialConverter, TheHolesCanBeInAnotherImage)
{
	const auto column = [](std::uint32_t x) { return x < 4 ? 0 : 255; };
	SourceModel model;
	model.images = { file("Color", 8, 8, slopes), file("Grey", 8, 8, [&](std::uint32_t x, std::uint32_t) { return Pixel{ column(x), column(x), column(x), 255 }; }),
		file("Alpha", 8, 8, [&](std::uint32_t x, std::uint32_t) { return Pixel{ 9, 9, 9, column(x) }; }) };
	const auto colorOf = [&](const SourceMaterial& material) {
		model.materials = { material };
		const MotifData motif = convert(model);
		return motif.materials.at(0).baseColorMap != kNoIndex ? motif.textures.at(motif.materials[0].baseColorMap).hash : 0;
	};
	const auto expected = [&](const Painter& pixel) {
		return lattice::assettool::compressImage(lattice::assettool::prepareImage(paint(8, 8, ColorSpace::Srgb, pixel), { .alphaCutoff = 0.5f }), ImageContent::Values).hash;
	};
	const std::uint64_t holes = expected([&](std::uint32_t x, std::uint32_t y) { Pixel p = slopes(x, y); p[3] = column(x); return p; });
	EXPECT_EQ(colorOf({ .baseColorMap = 0, .opacityMap = 1, .masked = true }), holes);	// white is solid
	EXPECT_EQ(colorOf({ .baseColorMap = 0, .opacityMap = 2, .masked = true }), holes);	// its alpha, not its grey
	EXPECT_EQ(colorOf({ .opacityMap = 1, .masked = true }), expected([&](std::uint32_t x, std::uint32_t) { return Pixel{ 255, 255, 255, column(x) }; }));
	EXPECT_EQ(colorOf({ .baseColorMap = 2, .opacityMap = 2, .masked = true }), expected([&](std::uint32_t x, std::uint32_t) { return Pixel{ 9, 9, 9, column(x) }; }));
	EXPECT_EQ(colorOf({ .baseColorMap = 0, .opacityMap = 1 }), hashOf(paint(8, 8, ColorSpace::Srgb, slopes)));	// nothing is masked
}

TEST_F(MaterialConverter, TheSmallerOfTwoImagesGrows)
{
	SourceModel model;
	model.images = { file("Metal", 4, 16, [](auto, auto) { return Pixel{ 9, 100, 50, 255 }; }), file("Occlusion", 8, 8, [](auto, auto) { return Pixel{ 70, 0, 0, 255 }; }) };
	model.materials = { { .metallicRoughnessMap = 0, .occlusionMap = 1 } };
	const MotifData motif = convert(model);
	EXPECT_EQ(motif.textures.at(0).hash, hashOf(paint(8, 16, ColorSpace::Linear, [](auto, auto) { return Pixel{ 70, 100, 50, 255 }; })));
	EXPECT_TRUE(report.warnings.empty());
}

// --- Relief ---

TEST_F(MaterialConverter, TheScaleOfTheReliefGoesIntoTheImage)
{
	// (0.6, 0, 0.8): twice as steep is (1.2, 0, 0.8), of length 1 again (0.832, 0, 0.555).
	SourceModel model;
	model.images = { file("Relief", 4, 4, [](auto, auto) { return Pixel{ 204, 128, 230, 255 }; }) };
	model.materials = { { .normalMap = 0, .normalScale = 2.0f } };
	const MotifTexture texture = convert(model).textures.at(0);
	// A block of a plain BC5 image starts with the value of its red; the one of its green is 8 bytes further.
	EXPECT_NEAR(std::to_integer<int>(texture.levels[0][0]), 234, 1);
	EXPECT_NEAR(std::to_integer<int>(texture.levels[0][8]), 128, 1);
}

TEST_F(MaterialConverter, TheGreenOfTheReliefCanBeFlipped)
{
	SourceModel model;
	model.images = { file("Relief", 8, 8, slopes) };
	model.materials = { { .baseColorMap = 0, .normalMap = 0, .metallicRoughnessMap = 0 } };
	const MotifData same = convert(model);
	MotifData flipped = motifWith({ 0 });
	ASSERT_TRUE(convertMaterials(model, true, flipped, report)) << report.error;
	const Image expected = paint(8, 8, ColorSpace::Linear, [](auto x, auto y) { const Pixel color = slopes(x, y); return Pixel{ color[0], 255 - color[1], color[2], 255 }; });
	EXPECT_EQ(flipped.textures.at(flipped.materials.at(0).normalMap).hash, hashOf(expected, ImageContent::Normals));
	// Only the relief.
	EXPECT_EQ(flipped.textures.at(flipped.materials[0].baseColorMap).hash, same.textures.at(same.materials.at(0).baseColorMap).hash);
	EXPECT_EQ(flipped.textures.at(flipped.materials[0].ormMap).hash, same.textures.at(same.materials[0].ormMap).hash);
}

// --- What is said ---

TEST_F(MaterialConverter, SaysThatAnImageIsResized)
{
	SourceModel model;
	model.images = { file("Wood", 5, 6, slopes) };
	model.materials = { { .baseColorMap = 0, .emissiveMap = 0 } };
	const MotifData motif = convert(model);
	EXPECT_EQ(motif.textures.at(0).width, 4u);
	EXPECT_EQ(motif.textures[0].height, 8u);
	ASSERT_EQ(report.warnings.size(), 1u);	// once, for both uses
	EXPECT_EQ(report.warnings[0], "image \"Wood\" is resized from 5 x 6 to 4 x 8: its sides must be multiples of 4");
}

TEST_F(MaterialConverter, RefusesADamagedImageOrValue)
{
	SourceModel model;
	model.images = { file("Wood", 8, 8, slopes) };
	model.images[0].file.resize(4);
	for (const SourceMaterial& material : { SourceMaterial{ .baseColorMap = 0 }, SourceMaterial{ .normalMap = 0 }, SourceMaterial{ .metallicRoughnessMap = 0 }, SourceMaterial{ .occlusionMap = 0 } }) {
		model.materials = { material };
		MotifData motif = motifWith({ 0 });
		EXPECT_FALSE(convertMaterials(model, false, motif, report));
		EXPECT_NE(report.error.find("image \"Wood\" cannot be read"), std::string::npos) << report.error;
	}
	model.materials = { { .name = "Lamp", .emissive = Vec3(0.0f, std::numeric_limits<float>::infinity(), 0.0f) } };
	MotifData motif = motifWith({ 0 });
	EXPECT_FALSE(convertMaterials(model, false, motif, report));
	EXPECT_NE(report.error.find("material \"Lamp\""), std::string::npos) << report.error;
}
