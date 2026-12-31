#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "Logging/Logger.h"
#include "Math/Vector.h"
#include "RHI/Shader.h"
#include "Renderer/Material.h"
#include "Renderer/Surface.h"

// ADR-0021, step 5: the values of a material, set by name. No GPU is needed: the surface is written by
// hand. The drawing is in SurfaceTests.cpp.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Vec2;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::Material;
	using lattice::renderer::Surface;
	using lattice::rhi::ShaderBinding;
	using lattice::rhi::ShaderBindingKind;
	using lattice::rhi::ShaderMember;
	using lattice::rhi::ShaderValueType;

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category category, std::string_view msg, std::string_view) override
		{
			if (category == Category::Renderer && level >= Level::Error)
				_errors.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
	};

	class RendererMaterial : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));

			surface.name = "Crate";
			readBindings(surface, {
				ShaderBinding{ ShaderBindingKind::ConstantBuffer, 0, 64, "LatticeFrame", {} },
				ShaderBinding{ ShaderBindingKind::ConstantBuffer, 3, 48, "Material", {
					ShaderMember{ "one", ShaderValueType::Float, 0 },
					ShaderMember{ "two", ShaderValueType::Float2, 4 },
					ShaderMember{ "three", ShaderValueType::Float3, 16 },
					ShaderMember{ "four", ShaderValueType::Float4, 32 },
				} },
				ShaderBinding{ ShaderBindingKind::Texture, 2, 0, "colorMap", {} },
				ShaderBinding{ ShaderBindingKind::Texture, 8, 0, "LatticeShadows", {} },
				ShaderBinding{ ShaderBindingKind::Sampler, 1, 0, "smooth", {} },
				ShaderBinding{ ShaderBindingKind::Sampler, 4, 0, "LatticeSampler", {} },
			});
		}

		void TearDown() override
		{
			Logger& logger = Logger::getInstance();
			logger.flush();
			for (const std::string& error : errors)
				ADD_FAILURE() << error;
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		static float floatAt(const Material& material, std::size_t offset)
		{
			float value = 0.0f;
			std::memcpy(&value, material.values().data() + offset, sizeof(value));
			return value;
		}

		// One error, with all of these words, and forgets it.
		void expectError(std::initializer_list<std::string_view> words)
		{
			Logger::getInstance().flush();
			ASSERT_EQ(errors.size(), 1u);
			for (const std::string_view word : words)
				EXPECT_NE(errors[0].find(word), std::string::npos) << word << " is not in: " << errors[0];
			errors.clear();
		}

		std::vector<std::string> errors;
		Surface surface;
	private:
		Level _previousLevel{ Level::Info };
	};
}

TEST_F(RendererMaterial, ASurfaceLeavesOutTheResourcesOfTheEngine)
{
	EXPECT_EQ(surface.valuesSize, 48u);
	EXPECT_EQ(surface.values.size(), 4u);
	ASSERT_EQ(surface.textures.size(), 1u);
	EXPECT_EQ(surface.textures[0].name, "colorMap");
	EXPECT_EQ(surface.textures[0].slot, 2u);
	ASSERT_EQ(surface.samplers.size(), 1u);
	EXPECT_EQ(surface.samplers[0].name, "smooth");
	EXPECT_EQ(surface.samplers[0].slot, 1u);
}

TEST_F(RendererMaterial, StartsAtZero)
{
	const Material material(surface, "Wood");
	EXPECT_EQ(material.name(), "Wood");
	EXPECT_EQ(material.surfaceName(), "Crate");
	ASSERT_EQ(material.values().size(), 48u);
	EXPECT_TRUE(std::all_of(material.values().begin(), material.values().end(), [](std::byte b) { return b == std::byte{ 0 }; }));
}

TEST_F(RendererMaterial, ThePipelineHidesTheRightSide)
{
	using lattice::rhi::CullMode;
	for (std::uint32_t i = 0; i < 3; ++i)
		surface.pipelines[i] = { i, 1 };
	const Material leaf(surface, "Leaf", true);
	const Material wood(surface, "Wood");
	EXPECT_TRUE(leaf.isTwoSided());
	EXPECT_FALSE(wood.isTwoSided());
	EXPECT_EQ(wood.cullMode(), CullMode::Back);
	EXPECT_EQ(wood.cullMode(true), CullMode::Front);
	EXPECT_EQ(leaf.cullMode(), CullMode::None);
	EXPECT_EQ(leaf.cullMode(true), CullMode::None);
	EXPECT_EQ(wood.pipeline(), surface.pipelines[static_cast<std::size_t>(CullMode::Back)]);
	EXPECT_EQ(wood.pipeline(true), surface.pipelines[static_cast<std::size_t>(CullMode::Front)]);
	EXPECT_EQ(leaf.pipeline(), surface.pipelines[static_cast<std::size_t>(CullMode::None)]);
}

TEST_F(RendererMaterial, AMaskAddsWhatOnlyTheAlphaReads)
{
	// The shader of the mask reads the same cbuffer, the same sampler, and one more texture.
	Surface masked = surface;
	masked.isMasked = true;
	readBindings(masked, {
		ShaderBinding{ ShaderBindingKind::ConstantBuffer, 3, 48, "Material", surface.values },
		ShaderBinding{ ShaderBindingKind::Texture, 2, 0, "colorMap", {} },
		ShaderBinding{ ShaderBindingKind::Texture, 5, 0, "holesMap", {} },
		ShaderBinding{ ShaderBindingKind::Sampler, 1, 0, "smooth", {} },
	});
	EXPECT_EQ(masked.values.size(), 4u);
	EXPECT_EQ(masked.samplers.size(), 1u);
	ASSERT_EQ(masked.textures.size(), 2u);
	EXPECT_EQ(masked.textures[1].name, "holesMap");
	EXPECT_EQ(masked.textures[1].slot, 5u);

	for (std::uint32_t i = 0; i < 3; ++i)
		masked.motionPipelines[i] = { i, 1 };
	masked.shadowPipeline = { 7, 1 };
	const Material leaf(masked, "Leaf");
	EXPECT_TRUE(leaf.isMasked());
	EXPECT_EQ(leaf.motionPipeline(true), masked.motionPipelines[static_cast<std::size_t>(lattice::rhi::CullMode::Front)]);
	EXPECT_EQ(leaf.shadowPipeline(), masked.shadowPipeline);
	const Material wood(surface, "Wood");
	EXPECT_FALSE(wood.isMasked());
	EXPECT_TRUE(wood.motionPipeline().isNull());
	EXPECT_TRUE(wood.shadowPipeline().isNull());
}

TEST_F(RendererMaterial, OnlyARealChangeGivesANewVersion)
{
	Material material(surface, "Wood");
	std::uint64_t version = material.version();
	const auto expectChange = [&](bool isExpected, const auto& change) {
		change();
		EXPECT_EQ(material.version() != version, isExpected);
		version = material.version();
	};
	expectChange(true, [&] { material.set("one", 1.0f); });
	expectChange(false, [&] { material.set("one", 1.0f); });
	expectChange(true, [&] { material.setTexture("colorMap", { 3, 1 }); });
	expectChange(false, [&] { material.setTexture("colorMap", { 3, 1 }); });
	expectChange(true, [&] { material.setTexture("colorMap", {}); });
	expectChange(true, [&] { material.setSampler("smooth", { 4, 1 }); });
	expectChange(false, [&] { material.setSampler("smooth", { 4, 1 }); });
	expectChange(true, [&] { material.setAlphaCutoff(0.25f); });
	expectChange(false, [&] { material.setAlphaCutoff(0.25f); });
	EXPECT_EQ(material.alphaCutoff(), 0.25f);
}

TEST_F(RendererMaterial, EachValueGoesToItsPlace)
{
	Material material(surface, "Wood");
	material.set("four", Vec4(7.0f, 8.0f, 9.0f, 10.0f));
	material.set("one", 1.0f);
	material.set("three", Vec3(4.0f, 5.0f, 6.0f));
	material.set("two", Vec2(2.0f, 3.0f));
	const float expected[12] = { 1, 2, 3, 0, 4, 5, 6, 0, 7, 8, 9, 10 };
	for (std::size_t i = 0; i < 12; ++i)
		EXPECT_EQ(floatAt(material, i * 4), expected[i]) << i;

	material.set("one", -1.0f);	// again
	EXPECT_EQ(floatAt(material, 0), -1.0f);
	EXPECT_EQ(floatAt(material, 4), 2.0f);
}

TEST_F(RendererMaterial, MaterialsOfOneSurfaceHaveTheirOwnValues)
{
	Material wood(surface, "Wood");
	const Material metal(surface, "Metal");
	wood.set("one", 1.0f);
	EXPECT_EQ(floatAt(metal, 0), 0.0f);
}

// What an editor shows.
TEST_F(RendererMaterial, GivesItsValuesWithTheirNames)
{
	Material material(surface, "Wood");
	material.set("one", 0.25f);
	material.set("four", Vec4(1.0f, 2.0f, 3.0f, 4.0f));
	const std::vector<lattice::renderer::NamedValue> values = material.namedValues();
	ASSERT_EQ(values.size(), 4u);
	EXPECT_EQ(values[0].name, "one");
	EXPECT_EQ(std::get<float>(values[0].value), 0.25f);
	EXPECT_EQ(std::get<Vec2>(values[1].value), Vec2());
	EXPECT_EQ(std::get<Vec3>(values[2].value), Vec3());
	EXPECT_EQ(values[3].name, "four");
	EXPECT_EQ(std::get<Vec4>(values[3].value), Vec4(1.0f, 2.0f, 3.0f, 4.0f));
	EXPECT_EQ(material.textureNames(), std::vector<std::string>{ "colorMap" });
}

TEST_F(RendererMaterial, AnUnknownNameListsTheOnesThatExist)
{
	Material material(surface, "Wood");
	material.set("roughnes", 1.0f);
	expectError({ "Wood", "Crate has no value roughnes", "one (float), two (float2), three (float3), four (float4)" });
	material.set("One", 1.0f);	// case counts, as in HLSL
	expectError({ "no value One" });
	material.set("colorMap", 1.0f);	// a texture is not a value
	expectError({ "no value colorMap" });
	material.setTexture("one", {});
	expectError({ "Crate has no texture one", "Its textures: colorMap" });
	material.setSampler("sharp", {});
	expectError({ "Crate has no sampler sharp", "Its samplers: smooth" });
	EXPECT_TRUE(std::all_of(material.values().begin(), material.values().end(), [](std::byte b) { return b == std::byte{ 0 }; }));
}

TEST_F(RendererMaterial, AValueOfAnotherTypeIsRefused)
{
	Material material(surface, "Wood");
	material.set("three", Vec3(1.0f, 2.0f, 3.0f));
	material.set("three", Vec4(9.0f, 9.0f, 9.0f, 9.0f));
	expectError({ "three of the surface Crate is a float3, not a float4", "one (float)" });
	material.set("one", Vec2(9.0f, 9.0f));
	expectError({ "is a float, not a float2" });
	material.set("four", 9.0f);
	expectError({ "is a float4, not a float" });
	EXPECT_EQ(floatAt(material, 16), 1.0f);	// unchanged
	EXPECT_EQ(floatAt(material, 28), 0.0f);
	EXPECT_EQ(floatAt(material, 0), 0.0f);
}

TEST_F(RendererMaterial, ASurfaceWithoutAnything)
{
	const Surface empty{ .name = "Empty" };
	Material material(empty, "");
	EXPECT_TRUE(material.values().empty());
	material.set("one", 1.0f);
	expectError({ "Its values: none" });
	material.setTexture("map", {});
	expectError({ "Its textures: none" });
}
