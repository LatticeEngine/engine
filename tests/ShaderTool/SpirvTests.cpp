#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "RHI/Shader.h"
#include "ShaderTool/Spirv.h"

// ADR-0027, section 6: the resources found in SPIR-V. The modules are written by hand, word by word: no
// GPU and no compiler needed.

namespace {
	using lattice::rhi::ShaderBinding;
	using lattice::rhi::ShaderBindingKind;
	using lattice::shadertool::SpirvResource;
	using lattice::shadertool::findBindingError;
	using lattice::shadertool::readSpirvResources;
	using Words = std::vector<std::uint32_t>;

	constexpr std::uint32_t kBinding = 33;
	constexpr std::uint32_t kSet = 34;

	// A module: the header, then these instructions one after the other.
	Words module(const std::vector<Words>& instructions)
	{
		Words words = { 0x07230203, 0x00010600, 0, 100, 0 };
		for (const Words& instruction : instructions)
			words.insert(words.end(), instruction.begin(), instruction.end());
		return words;
	}

	Words decorate(std::uint32_t id, std::uint32_t decoration, std::uint32_t value)
	{
		return { 0x00040047, id, decoration, value };
	}

	std::optional<std::vector<SpirvResource>> read(const Words& words)
	{
		return readSpirvResources(std::as_bytes(std::span(words)));
	}
}

TEST(Spirv, AResourceHasItsNameSetAndBinding)
{
	// What DXC writes for Texture2D image : register(t3).
	const auto resources = read(module({
		{ 0x00040005, 4, 0x67616D69, 0x00000065 },	// "imag", "e"
		decorate(4, kSet, 0), decorate(4, kBinding, 11) }));
	ASSERT_TRUE(resources.has_value());
	ASSERT_EQ(resources->size(), 1u);
	EXPECT_EQ((*resources)[0].name, "image");
	EXPECT_EQ((*resources)[0].set, 0u);
	EXPECT_EQ((*resources)[0].binding, 11u);
}

TEST(Spirv, ANameCanFillItsWords)
{
	// Four letters: the zero that ends them has a word of its own.
	const auto resources = read(module({ { 0x00040005, 4, 0x67616D69, 0 }, decorate(4, kBinding, 8) }));
	ASSERT_TRUE(resources.has_value());
	ASSERT_EQ(resources->size(), 1u);
	EXPECT_EQ((*resources)[0].name, "imag");
}

TEST(Spirv, ResourcesAreSortedAndTheirInstructionsMixed)
{
	const auto resources = read(module({
		decorate(9, kBinding, 40), decorate(5, kBinding, 32), decorate(7, kSet, 1),
		decorate(9, kSet, 0), decorate(7, kBinding, 2), decorate(5, kSet, 0) }));
	ASSERT_TRUE(resources.has_value());
	ASSERT_EQ(resources->size(), 3u);
	EXPECT_EQ((*resources)[0].binding, 32u);
	EXPECT_EQ((*resources)[1].binding, 40u);
	EXPECT_EQ((*resources)[2].set, 1u);
	EXPECT_EQ((*resources)[2].binding, 2u);
	EXPECT_TRUE((*resources)[0].name.empty());
}

TEST(Spirv, WhatHasNoBindingIsNotAResource)
{
	const auto resources = read(module({
		{ 0x00040005, 1, 0x6E69616D, 0 },	// "main"
		decorate(3, 30, 0),					// Location
		{ 0x00030047, 2, 2 },				// Block: a decoration without a value
		{ 0x00010038 } }));					// an instruction of one word
	ASSERT_TRUE(resources.has_value());
	EXPECT_TRUE(resources->empty());
}

TEST(Spirv, WhatIsNotSpirvIsRefused)
{
	EXPECT_FALSE(read({}).has_value());
	EXPECT_FALSE(read({ 0x07230203, 0x00010600, 0, 100 }).has_value());	// the header is cut
	EXPECT_FALSE(read({ 0x43425844, 0, 0, 0, 0, 0 }).has_value());		// "DXBC": the file of D3D12

	const Words words = module({ decorate(4, kBinding, 11) });
	const auto bytes = std::as_bytes(std::span(words));
	EXPECT_TRUE(readSpirvResources(bytes).has_value());
	EXPECT_FALSE(readSpirvResources(bytes.first(bytes.size() - 1)).has_value());	// not whole words
}

TEST(Spirv, AWrongInstructionSizeIsRefused)
{
	EXPECT_FALSE(read(module({ { 0x00000047, 4, kBinding, 11 } })).has_value());	// 0: the reader would not move
	EXPECT_FALSE(read(module({ { 0x00050047, 4, kBinding, 11 } })).has_value());	// past the end
}

// --- The bindings of the DXIL against those of the SPIR-V ---

namespace {
	// One resource of each letter, as the DXIL gives them, then as the SPIR-V should.
	const std::vector<ShaderBinding> kBindings = {
		{ ShaderBindingKind::ConstantBuffer, 0, 64, "Camera", {} },
		{ ShaderBindingKind::Texture, 3, 0, "image", {} },
		{ ShaderBindingKind::Sampler, 0, 0, "imageSampler", {} },
		{ ShaderBindingKind::StorageBuffer, 1, 16, "result", {} }
	};
	const std::vector<SpirvResource> kResources = { { 0, 0, "Camera" }, { 0, 11, "image" }, { 0, 32, "imageSampler" }, { 0, 41, "result" } };
}

TEST(SpirvBindings, TheSameResourcesAtTheirPlacesAreAccepted)
{
	EXPECT_EQ(findBindingError(kBindings, kResources), std::nullopt);
	EXPECT_EQ(findBindingError({}, {}), std::nullopt);
}

TEST(SpirvBindings, AResourceAtAnotherPlaceIsRefused)
{
	// What DXC writes without the shift of the textures.
	std::vector<SpirvResource> resources = kResources;
	resources[1].binding = 3;
	EXPECT_EQ(findBindingError(kBindings, resources), "image (t3) should be at binding 11 in the SPIR-V, and is not there");
}

TEST(SpirvBindings, AResourceOnlyTheSpirvHasIsRefused)
{
	std::vector<SpirvResource> resources = kResources;
	resources.push_back({ 0, 9, "unused" });
	EXPECT_EQ(findBindingError(kBindings, resources), "unused is at binding 9 in the SPIR-V, but the DXIL does not read it");
}

TEST(SpirvBindings, AnotherSetIsRefused)
{
	// Its number is the right one: only its set is wrong.
	std::vector<SpirvResource> resources = kResources;
	resources[1].set = 1;
	EXPECT_EQ(findBindingError(kBindings, resources), "image is in descriptor set 1 in the SPIR-V: only set 0 is used");
}
