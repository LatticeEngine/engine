#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "Platform/Platform.h"
#include "RHI/Shader.h"
#include "RHI/ShaderFile.h"

// ADR-0017, section 5, ADR-0018, section 4, and ADR-0021, section 6: rhi::loadShader. The build compiles
// tests/Shaders/*.hlsl into .shader files in shaders/ next to lattice_rhi_tests.exe
// (lattice_add_shaders in tests/CMakeLists.txt). No GPU is needed: loading only reads files.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Backend;
	using lattice::rhi::ShaderBinding;
	using lattice::rhi::ShaderBindingKind;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderFormat;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::ShaderValueType;
	using lattice::rhi::encodeShaderFile;
	using lattice::rhi::loadShader;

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

	// The Renderer errors logged during a test.
	class LoadShader : public ::testing::Test {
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

		std::vector<std::string> errors;

	private:
		Level _previousLevel{Level::Info};
	};

	// A DXIL file is a DXBC container: it starts with the four bytes "DXBC".
	bool startsWithDxbc(const std::vector<std::byte>& code)
	{
		return code.size() >= 4
			&& code[0] == std::byte{'D'} && code[1] == std::byte{'X'}
			&& code[2] == std::byte{'B'} && code[3] == std::byte{'C'};
	}

	// A .shader file written by the test itself into shaders/, removed at the end of the test.
	class ScratchShaderFile {
	public:
		ScratchShaderFile(std::string_view fileName, const std::vector<std::byte>& bytes)
			: _path(lattice::platform::executableDirectory() / "shaders" / fileName)
		{
			std::ofstream file(_path, std::ios::binary | std::ios::trunc);
			file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		}
		~ScratchShaderFile()
		{
			std::error_code ignored;
			std::filesystem::remove(_path, ignored);
		}
		ScratchShaderFile(const ScratchShaderFile&) = delete;
		ScratchShaderFile& operator=(const ScratchShaderFile&) = delete;

	private:
		std::filesystem::path _path;
	};

	const ShaderBinding* findSlot(const ShaderBytecode& shader, std::uint8_t slot)
	{
		const auto it = std::find_if(shader.bindings.begin(), shader.bindings.end(),
			[slot](const ShaderBinding& binding) { return binding.slot == slot; });
		return it == shader.bindings.end() ? nullptr : &*it;
	}
}

TEST_F(LoadShader, ReadsACompiledVertexShader)
{
	const std::optional shader = loadShader(Backend::D3D12, "Test", ShaderStage::Vertex);
	ASSERT_TRUE(shader.has_value());
	EXPECT_EQ(shader->stage, ShaderStage::Vertex);
	EXPECT_TRUE(startsWithDxbc(shader->code));
	EXPECT_TRUE(errors.empty());
}

TEST_F(LoadShader, ReadsACompiledPixelShader)
{
	const std::optional shader = loadShader(Backend::D3D12, "Test", ShaderStage::Pixel);
	ASSERT_TRUE(shader.has_value());
	EXPECT_EQ(shader->stage, ShaderStage::Pixel);
	EXPECT_TRUE(startsWithDxbc(shader->code));
}

TEST_F(LoadShader, TheStagePicksTheFile)
{
	const std::optional vertex = loadShader(Backend::D3D12, "Test", ShaderStage::Vertex);
	const std::optional pixel = loadShader(Backend::D3D12, "Test", ShaderStage::Pixel);
	ASSERT_TRUE(vertex.has_value());
	ASSERT_TRUE(pixel.has_value());
	EXPECT_NE(vertex->code, pixel->code);
}

TEST_F(LoadShader, AMissingShaderLogsItsPath)
{
	const std::optional shader = loadShader(Backend::D3D12, "DoesNotExist", ShaderStage::Vertex);
	EXPECT_FALSE(shader.has_value());
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("DoesNotExist.vs.d3d12.shader"), std::string::npos);
	EXPECT_NE(errors[0].find("shaders"), std::string::npos);
}

TEST_F(LoadShader, AMissingStageLogsAnError)
{
	// Test.cs.hlsl does not exist: the compute stage has no file.
	EXPECT_FALSE(loadShader(Backend::D3D12, "Test", ShaderStage::Compute).has_value());
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Test.cs.d3d12.shader"), std::string::npos);
}

TEST_F(LoadShader, BackendsWithoutCompiledShadersLogAnError)
{
	for (const Backend backend : { Backend::Auto, Backend::OpenGL })
		EXPECT_FALSE(loadShader(backend, "Test", ShaderStage::Vertex).has_value());
	ASSERT_EQ(errors.size(), 2u);
	EXPECT_NE(errors[0].find("Auto"), std::string::npos);
	EXPECT_NE(errors[1].find("OpenGL"), std::string::npos);
}

TEST_F(LoadShader, EachBackendHasItsOwnFiles)
{
	// Of a shader that does not exist: the error says which file was looked for.
	EXPECT_FALSE(loadShader(Backend::D3D12, "Nothing", ShaderStage::Pixel).has_value());
	EXPECT_FALSE(loadShader(Backend::Vulkan, "Nothing", ShaderStage::Pixel).has_value());
	ASSERT_EQ(errors.size(), 2u);
	EXPECT_NE(errors[0].find("Nothing.ps.d3d12.shader"), std::string::npos);
	EXPECT_NE(errors[1].find("Nothing.ps.vulkan.shader"), std::string::npos);
}

TEST_F(LoadShader, AShaderWithoutConstantsHasNoBindings)
{
	const std::optional shader = loadShader(Backend::D3D12, "Test", ShaderStage::Vertex);
	ASSERT_TRUE(shader.has_value());
	EXPECT_TRUE(shader->bindings.empty());
}

TEST_F(LoadShader, TheBindingsComeFromReflection)
{
	const std::optional shader = loadShader(Backend::D3D12, "Constants", ShaderStage::Vertex);
	ASSERT_TRUE(shader.has_value());
	EXPECT_TRUE(startsWithDxbc(shader->code));
	ASSERT_EQ(shader->bindings.size(), 2u);

	const ShaderBinding* camera = findSlot(*shader, 0);
	ASSERT_NE(camera, nullptr);
	EXPECT_EQ(camera->kind, ShaderBindingKind::ConstantBuffer);
	EXPECT_EQ(camera->size, 64u);

	const ShaderBinding* object = findSlot(*shader, 2);
	ASSERT_NE(object, nullptr);
	EXPECT_EQ(object->size, 32u);
	EXPECT_TRUE(errors.empty());
}

TEST_F(LoadShader, TexturesAndSamplersAreBindings)
{
	const std::optional shader = loadShader(Backend::D3D12, "Textured", ShaderStage::Pixel);
	ASSERT_TRUE(shader.has_value());
	const auto count = [&](ShaderBindingKind kind, std::uint8_t slot, std::uint32_t size) {
		return std::count_if(shader->bindings.begin(), shader->bindings.end(), [&](const ShaderBinding& binding) {
			return binding.kind == kind && binding.slot == slot && binding.size == size;
		});
	};
	EXPECT_EQ(shader->bindings.size(), 5u);	// t1 is never read
	EXPECT_EQ(count(ShaderBindingKind::ConstantBuffer, 0, 16), 1);
	EXPECT_EQ(count(ShaderBindingKind::Texture, 0, 0), 1);
	EXPECT_EQ(count(ShaderBindingKind::Texture, 15, 0), 1);
	EXPECT_EQ(count(ShaderBindingKind::Sampler, 0, 0), 1);
	EXPECT_EQ(count(ShaderBindingKind::Sampler, 7, 0), 1);
	EXPECT_TRUE(errors.empty());
}

TEST_F(LoadShader, BuffersAndStorageAreBindingsOfAComputeShader)
{
	const std::optional shader = loadShader(Backend::D3D12, "Storage", ShaderStage::Compute);
	ASSERT_TRUE(shader.has_value());
	EXPECT_EQ(shader->stage, ShaderStage::Compute);
	const auto count = [&](ShaderBindingKind kind, std::uint8_t slot, std::uint32_t size, std::string_view name) {
		return std::count_if(shader->bindings.begin(), shader->bindings.end(), [&](const ShaderBinding& binding) {
			return binding.kind == kind && binding.slot == slot && binding.size == size && binding.name == name && binding.members.empty();
		});
	};
	EXPECT_EQ(shader->bindings.size(), 4u);
	EXPECT_EQ(count(ShaderBindingKind::Buffer, 1, 32, "items"), 1);	// the bytes of one Item
	EXPECT_EQ(count(ShaderBindingKind::StorageBuffer, 0, 4, "visible"), 1);
	EXPECT_EQ(count(ShaderBindingKind::StorageTexture, 1, 0, "image"), 1);
	EXPECT_TRUE(errors.empty());
}

TEST_F(LoadShader, NamesComeFromTheHlsl)
{
	const std::optional shader = loadShader(Backend::D3D12, "Textured", ShaderStage::Pixel);
	ASSERT_TRUE(shader.has_value());
	const auto nameOf = [&](ShaderBindingKind kind, std::uint8_t slot) -> std::string {
		for (const ShaderBinding& binding : shader->bindings)
			if (binding.kind == kind && binding.slot == slot)
				return binding.name;
		return "none";
	};
	EXPECT_EQ(nameOf(ShaderBindingKind::ConstantBuffer, 0), "Material");
	EXPECT_EQ(nameOf(ShaderBindingKind::Texture, 0), "first");
	EXPECT_EQ(nameOf(ShaderBindingKind::Texture, 15), "last");
	EXPECT_EQ(nameOf(ShaderBindingKind::Sampler, 0), "smooth");
	EXPECT_EQ(nameOf(ShaderBindingKind::Sampler, 7), "sharp");
}

TEST_F(LoadShader, MembersHaveTheirNameTypeAndOffset)
{
	const std::optional shader = loadShader(Backend::D3D12, "Members", ShaderStage::Pixel);
	ASSERT_TRUE(shader.has_value());
	ASSERT_EQ(shader->bindings.size(), 1u);
	const ShaderBinding& buffer = shader->bindings[0];
	EXPECT_EQ(buffer.name, "Values");
	EXPECT_EQ(buffer.size, 160u);

	struct Expected { const char* name; ShaderValueType type; std::uint32_t offset; };
	const Expected expected[] = {
		{ "one", ShaderValueType::Float, 0 },
		{ "three", ShaderValueType::Float3, 4 },
		{ "two", ShaderValueType::Float2, 16 },
		{ "neverRead", ShaderValueType::Float, 24 },
		{ "four", ShaderValueType::Float4, 32 },	// a value never crosses 16 bytes
		{ "matrix4", ShaderValueType::Other, 48 },
		{ "array", ShaderValueType::Other, 112 },
		{ "integer", ShaderValueType::Other, 132 },	// after the last float of the array
		{ "structure", ShaderValueType::Other, 144 },
	};
	ASSERT_EQ(buffer.members.size(), std::size(expected));
	for (std::size_t i = 0; i < std::size(expected); ++i) {
		EXPECT_EQ(buffer.members[i].name, expected[i].name);
		EXPECT_EQ(buffer.members[i].type, expected[i].type) << expected[i].name;
		EXPECT_EQ(buffer.members[i].offset, expected[i].offset) << expected[i].name;
	}
	EXPECT_TRUE(errors.empty());
}

TEST_F(LoadShader, AConstantBufferTheShaderNeverReadsIsNotABinding)
{
	const std::optional shader = loadShader(Backend::D3D12, "Constants", ShaderStage::Vertex);
	ASSERT_TRUE(shader.has_value());
	EXPECT_EQ(findSlot(*shader, 1), nullptr);
}

TEST_F(LoadShader, EveryShaderIsAlsoCompiledForVulkan)
{
#ifndef LATTICE_HAS_VULKAN_SHADERS
	GTEST_SKIP() << "the Vulkan SDK was not found: no shaders for Vulkan";
#endif
	// Every shader of the engine and of the tests. A file of a shader deleted since would fail: clean the build.
	const std::filesystem::path folder = lattice::platform::executableDirectory() / "shaders";
	int count = 0;
	for (const auto& entry : std::filesystem::directory_iterator(folder)) {
		const std::string file = entry.path().filename().string();
		const std::string_view end = ".d3d12.shader";
		if (!file.ends_with(end))
			continue;
		const std::string stem = file.substr(0, file.size() - end.size());	// Triangle.vs
		SCOPED_TRACE(stem);
		const std::size_t dot = stem.rfind('.');
		ASSERT_NE(dot, std::string::npos);
		const std::string name = stem.substr(0, dot);
		const std::string suffix = stem.substr(dot + 1);
		const ShaderStage stage = suffix == "vs" ? ShaderStage::Vertex : suffix == "ps" ? ShaderStage::Pixel : ShaderStage::Compute;

		const auto d3d12 = loadShader(Backend::D3D12, name, stage);
		const auto vulkan = loadShader(Backend::Vulkan, name, stage);
		ASSERT_TRUE(d3d12.has_value());
		ASSERT_TRUE(vulkan.has_value());
		++count;

		// The first word of every SPIR-V module.
		std::uint32_t magic = 0;
		ASSERT_GE(vulkan->code.size(), sizeof(magic));
		std::memcpy(&magic, vulkan->code.data(), sizeof(magic));
		EXPECT_EQ(magic, 0x07230203u);

		ASSERT_EQ(vulkan->bindings.size(), d3d12->bindings.size());
		for (std::size_t i = 0; i < d3d12->bindings.size(); ++i) {
			EXPECT_EQ(vulkan->bindings[i].name, d3d12->bindings[i].name);
			EXPECT_EQ(vulkan->bindings[i].kind, d3d12->bindings[i].kind);
			EXPECT_EQ(vulkan->bindings[i].slot, d3d12->bindings[i].slot);
			EXPECT_EQ(vulkan->bindings[i].size, d3d12->bindings[i].size);
		}
	}
	EXPECT_GT(count, 50);	// the test really looked at them
	EXPECT_TRUE(errors.empty());
}

TEST_F(LoadShader, AnInvalidFileLogsItsPath)
{
	const ScratchShaderFile scratch("Invalid.vs.d3d12.shader", {std::byte{'D'}, std::byte{'X'}, std::byte{'B'}, std::byte{'C'}});
	EXPECT_FALSE(loadShader(Backend::D3D12, "Invalid", ShaderStage::Vertex).has_value());
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Invalid.vs.d3d12.shader"), std::string::npos);
}

TEST_F(LoadShader, AFileOfAnotherStageIsRefused)
{
	ShaderBytecode pixel;
	pixel.stage = ShaderStage::Pixel;
	pixel.code = {std::byte{0}};
	const ScratchShaderFile scratch("WrongStage.vs.d3d12.shader", encodeShaderFile(pixel, ShaderFormat::DXIL));

	EXPECT_FALSE(loadShader(Backend::D3D12, "WrongStage", ShaderStage::Vertex).has_value());
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("WrongStage.vs.d3d12.shader"), std::string::npos);
}
