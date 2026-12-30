#include <gtest/gtest.h>

#include <cstdint>
#include <string>

#include "Asset/SceneFile.h"
#include "SceneTool/SceneText.h"

// ADR-0029, section 5: a scene as text, for Git.

namespace {
	using lattice::asset::ComponentData;
	using lattice::asset::SceneData;
	using lattice::math::Quat;
	using lattice::math::Vec2;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::scene::FieldValue;
	using lattice::scenetool::toText;

	// The text of one value, without its name.
	std::string valueText(const FieldValue& value)
	{
		SceneData scene;
		scene.nodes = { { .id = 1, .name = "n", .components = { { "C", { { "v", value } } } } } };
		const std::string text = toText(scene);
		const std::string before = "node 0000000000000001 \"n\"\n\tC\n\t\tv: ";
		if (!text.starts_with(before) || !text.ends_with("\n"))
			return "not as expected: " + text;
		return text.substr(before.size(), text.size() - before.size() - 1);
	}
}

TEST(SceneText, AnEmptySceneHasNoText)
{
	EXPECT_EQ(toText({}), "");
}

TEST(SceneText, ANodeIsALine)
{
	SceneData scene;
	scene.nodes = {
		{ .id = 7, .name = "post" },
		{ .id = 0x4D2, .parent = 7, .name = "lamp", .active = false },
		{ .id = 0xFFFFFFFFFFFFFFFF, .parent = 0x4D2, .name = "" },
		{ .id = 8, .name = "off", .active = false },
	};
	EXPECT_EQ(toText(scene),
		"node 0000000000000007 \"post\"\n"
		"node 00000000000004d2 \"lamp\" in 0000000000000007 (inactive)\n"
		"node ffffffffffffffff \"\" in 00000000000004d2\n"
		"node 0000000000000008 \"off\" (inactive)\n");
}

TEST(SceneText, ShowsTheComponentsAndTheirValues)
{
	SceneData scene;
	scene.nodes = {
		{ .id = 7, .name = "post", .components = {
			ComponentData{ "Transform", { { "position", Vec3(1.0f, 2.5f, -3.0f) }, { "interpolated", false } } },
			ComponentData{ "Sky", {} },
			ComponentData{ "Light", { { "type", std::string("Point") }, { "intensity", 800.0f } } } } },
		{ .id = 8, .name = "next" },
	};
	EXPECT_EQ(toText(scene),
		"node 0000000000000007 \"post\"\n"
		"\tTransform\n"
		"\t\tposition: 1 2.5 -3\n"
		"\t\tinterpolated: false\n"
		"\tSky\n"
		"\tLight\n"
		"\t\ttype: \"Point\"\n"
		"\t\tintensity: 800\n"
		"node 0000000000000008 \"next\"\n");
}

TEST(SceneText, ShowsEachTypeOfValue)
{
	EXPECT_EQ(valueText(true), "true");
	EXPECT_EQ(valueText(false), "false");
	EXPECT_EQ(valueText(std::int32_t{ -5 }), "-5");
	EXPECT_EQ(valueText(std::uint32_t{ 4000000000 }), "4000000000");
	EXPECT_EQ(valueText(0.1f), "0.1");
	EXPECT_EQ(valueText(Vec2(1.0f, 2.0f)), "1 2");
	EXPECT_EQ(valueText(Vec3(1.0f, 2.0f, 3.0f)), "1 2 3");
	EXPECT_EQ(valueText(Vec4(1.0f, 2.0f, 3.0f, 4.0f)), "1 2 3 4");
	EXPECT_EQ(valueText(Quat(0.0f, 0.5f, 0.0f, 1.0f)), "0 0.5 0 1");
	EXPECT_EQ(valueText(std::string("a \"b\"")), "\"a \\\"b\\\"\"");
}

// A name comes from a file: it cannot add a line.
TEST(SceneText, ANameStaysOnItsLine)
{
	SceneData scene;
	scene.nodes = { { .id = 1, .name = "a\nnode b" } };
	EXPECT_EQ(toText(scene), "node 0000000000000001 \"a\\x0anode b\"\n");
}
