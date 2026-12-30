#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Asset/SceneFile.h"
#include "Logging/Logger.h"
#include "Logging/Sink/Sink.h"

// ADR-0029, section 5: the .lscene file, in memory.

namespace {
	using lattice::asset::ComponentData;
	using lattice::asset::decodeSceneFile;
	using lattice::asset::encodeSceneFile;
	using lattice::asset::kSceneFileVersion;
	using lattice::asset::SceneData;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Vec3;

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

	class SceneFile : public ::testing::Test {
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
			EXPECT_FALSE(decodeSceneFile(file, name).has_value()) << what;
			ASSERT_EQ(errors.size(), 1u) << what;
			EXPECT_NE(errors[0].find(name), std::string::npos) << errors[0];
			EXPECT_NE(errors[0].find(what), std::string::npos) << errors[0];
		}

		// Another one each time: the logger does not write the same message twice in a row.
		std::string nextName() { return "Level" + std::to_string(_nameCount++) + ".lscene"; }

		std::vector<std::string> errors;

	private:
		int _nameCount = 0;
	};

	// A lamp that holds a bulb, and a crate that is off.
	SceneData level()
	{
		SceneData scene;
		scene.nodes = {
			{ .id = 0x1122334455667788, .name = "lamp", .components = {
				{ "Transform", { { "position", Vec3(1.0f, 2.0f, 3.0f) }, { "interpolated", true } } },
				{ "Light", { { "type", std::string("Point") }, { "intensity", 800.0f } } } } },
			{ .id = 7, .parent = 0x1122334455667788, .name = "bulb" },
			{ .id = 3, .name = "", .active = false, .components = { ComponentData{ "Sky", {} } } },
		};
		return scene;
	}

	std::vector<std::byte> bytes(std::initializer_list<int> values)
	{
		std::vector<std::byte> result;
		for (const int value : values)
			result.push_back(static_cast<std::byte>(value));
		return result;
	}

	// One node, without a component. Its id is at 12, its parent at 20, its name at 28, active at 31, its component count at 32.
	std::vector<std::byte> smallFile()
	{
		return bytes({ 'L', 'T', 'S', 'C', 1, 0, 0, 0, 1, 0, 0, 0,
			5, 0, 0, 0, 0, 0, 0, 0,  0, 0, 0, 0, 0, 0, 0, 0,  1, 0, 'a',  1,  0, 0, 0, 0 });
	}
}

TEST_F(SceneFile, IsReadBack)
{
	const std::optional<SceneData> scene = decodeSceneFile(encodeSceneFile(level()), "Level.lscene");
	ASSERT_TRUE(scene.has_value());
	EXPECT_EQ(*scene, level());
	EXPECT_TRUE(errors.empty());
}

TEST_F(SceneFile, AnEmptySceneIsAFileToo)
{
	const std::vector<std::byte> file = encodeSceneFile({});
	EXPECT_EQ(file, bytes({ 'L', 'T', 'S', 'C', 1, 0, 0, 0, 0, 0, 0, 0 }));
	const std::optional<SceneData> scene = decodeSceneFile(file, "Empty.lscene");
	ASSERT_TRUE(scene.has_value());
	EXPECT_TRUE(scene->nodes.empty());
}

// The layout of the files that exist: a change raises kSceneFileVersion.
TEST_F(SceneFile, TheLayoutDoesNotChange)
{
	SceneData scene;
	scene.nodes = { { .id = 5, .name = "a" } };
	EXPECT_EQ(encodeSceneFile(scene), smallFile());

	scene.nodes[0].components = { { "Fan", { { "on", true } } } };
	std::vector<std::byte> file = smallFile();
	file[32] = std::byte{ 1 };
	const std::vector<std::byte> fan = bytes({ 3, 0, 'F', 'a', 'n', 1, 0, 0, 0,  2, 0, 'o', 'n',  1, 1, 0, 0, 0, 1 });
	file.insert(file.end(), fan.begin(), fan.end());
	EXPECT_EQ(encodeSceneFile(scene), file);
}

TEST_F(SceneFile, AnotherKindOfFileIsRefused)
{
	std::vector<std::byte> file = smallFile();
	file[2] = std::byte{ 'M' };
	expectRefused(file, "not a scene file");
	file = smallFile();
	file[4] = std::byte{ kSceneFileVersion + 1 };
	expectRefused(file, "version 2");
}

TEST_F(SceneFile, AFileCutAnywhereIsRefused)
{
	const std::vector<std::byte> file = encodeSceneFile(level());
	ASSERT_FALSE(file.empty());
	for (std::size_t size = 0; size < file.size(); ++size) {
		errors.clear();
		EXPECT_FALSE(decodeSceneFile(std::span(file).first(size), nextName()).has_value()) << size;
		EXPECT_EQ(errors.size(), 1u) << size;
	}
}

TEST_F(SceneFile, BytesAfterTheEndAreRefused)
{
	std::vector<std::byte> file = smallFile();
	file.push_back(std::byte{ 0 });
	expectRefused(file, "1 bytes after its end");
}

TEST_F(SceneFile, AWrongIdIsRefused)
{
	SceneData scene = level();
	scene.nodes[1].id = 0;
	expectRefused(encodeSceneFile(scene), "node 1 (bulb) has no id");
	scene = level();
	scene.nodes[2].id = 7;
	expectRefused(encodeSceneFile(scene), "the id of another node");
}

TEST_F(SceneFile, AParentComesBeforeItsChildren)
{
	SceneData scene = level();
	scene.nodes[0].parent = 7;		// after it, and its own child
	expectRefused(encodeSceneFile(scene), "node 0 (lamp) has a parent that is not before it");
	scene = level();
	scene.nodes[1].parent = 7;		// itself
	expectRefused(encodeSceneFile(scene), "node 1 (bulb) has a parent that is not before it");
	scene.nodes[1].parent = 99;		// nobody
	expectRefused(encodeSceneFile(scene), "node 1 (bulb) has a parent that is not before it");
}

TEST_F(SceneFile, ActiveIsZeroOrOne)
{
	std::vector<std::byte> file = smallFile();
	file[31] = std::byte{ 2 };
	expectRefused(file, "node 0 (a)");
}

// No memory is taken for what cannot be there.
TEST_F(SceneFile, ACountThatLiesIsRefused)
{
	for (const std::size_t offset : { 8, 32 }) {	// the nodes, the components
		std::vector<std::byte> file = smallFile();
		for (std::size_t i = 0; i < 4; ++i)
			file[offset + i] = std::byte{ 0xFF };
		expectRefused(file, "ends in the middle");
	}
	std::vector<std::byte> file = smallFile();
	file[32] = std::byte{ 1 };
	const std::vector<std::byte> component = bytes({ 1, 0, 'F', 0xFF, 0xFF, 0xFF, 0xFF });	// and its fields
	file.insert(file.end(), component.begin(), component.end());
	expectRefused(file, "ends in the middle");
}

// Written by a newer engine: the rest of the scene is there.
TEST_F(SceneFile, AValueOfAnUnknownTypeIsLeftOut)
{
	std::vector<std::byte> file = smallFile();
	file[32] = std::byte{ 1 };
	const std::vector<std::byte> component = bytes({ 1, 0, 'F', 2, 0, 0, 0,
		1, 0, 'x', 200, 2, 0, 0, 0, 9, 9,
		1, 0, 'y', 1, 1, 0, 0, 0, 1 });
	file.insert(file.end(), component.begin(), component.end());
	const std::optional<SceneData> scene = decodeSceneFile(file, "New.lscene");
	ASSERT_TRUE(scene.has_value());
	const std::vector<ComponentData> expected{ { "F", { { "y", true } } } };
	EXPECT_EQ(scene->nodes.at(0).components, expected);
	EXPECT_TRUE(errors.empty());
}

// Any byte changed: refused or read, but the program goes on.
TEST_F(SceneFile, ADamagedFileIsHarmless)
{
	const std::vector<std::byte> file = encodeSceneFile(level());
	ASSERT_FALSE(file.empty());
	for (std::size_t i = 0; i < file.size(); ++i)
		for (const int flip : { 0x01, 0x80, 0xFF }) {
			std::vector<std::byte> damaged = file;
			damaged[i] ^= static_cast<std::byte>(flip);
			errors.clear();
			const bool isRead = decodeSceneFile(damaged, nextName()).has_value();
			EXPECT_EQ(errors.size(), isRead ? 0u : 1u) << i;
		}
}

// ---- On the disk -----------------------------------------------------------------------------

TEST_F(SceneFile, IsSavedAndLoaded)
{
	const std::filesystem::path folder = std::filesystem::path(testing::TempDir()) / std::filesystem::path(u8"lattice scene \u00e9");
	std::filesystem::create_directories(folder);
	const std::filesystem::path path = folder / "Level.lscene";

	EXPECT_TRUE(lattice::asset::saveSceneFile(path, level()));
	const std::optional<SceneData> scene = lattice::asset::loadSceneFile(path);
	std::filesystem::remove_all(folder);
	ASSERT_TRUE(scene.has_value());
	EXPECT_EQ(*scene, level());
	EXPECT_TRUE(errors.empty());
}

TEST_F(SceneFile, AFileThatCannotBeUsedIsOneError)
{
	const std::filesystem::path folder = std::filesystem::path(testing::TempDir()) / "lattice bad scene";
	std::filesystem::remove_all(folder);
	const std::filesystem::path path = folder / "Bad.lscene";

	EXPECT_FALSE(lattice::asset::loadSceneFile(path).has_value());	// it does not exist
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Bad.lscene"), std::string::npos) << errors[0];

	errors.clear();
	EXPECT_FALSE(lattice::asset::saveSceneFile(path, level()));		// its folder does not exist
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Bad.lscene"), std::string::npos) << errors[0];

	errors.clear();
	std::filesystem::create_directories(folder);
	std::ofstream(path) << "not a scene";
	EXPECT_FALSE(lattice::asset::loadSceneFile(path).has_value());
	std::filesystem::remove_all(folder);
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("not a scene file"), std::string::npos) << errors[0];
	EXPECT_NE(errors[0].find("Bad.lscene"), std::string::npos) << errors[0];
}
