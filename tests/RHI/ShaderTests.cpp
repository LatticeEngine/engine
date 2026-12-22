#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/Shader.h"

// ADR-0017, section 5: rhi::loadShader. The build compiles tests/Shaders/Test.vs.hlsl and
// Test.ps.hlsl into shaders/ next to lattice_tests.exe (lattice_add_shaders in
// tests/CMakeLists.txt). No GPU is needed: loading only reads files.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Backend;
	using lattice::rhi::ShaderStage;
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
	EXPECT_NE(errors[0].find("DoesNotExist.vs.dxil"), std::string::npos);
	EXPECT_NE(errors[0].find("shaders"), std::string::npos);
}

TEST_F(LoadShader, AMissingStageLogsAnError)
{
	// Test.cs.hlsl does not exist: the compute stage has no file.
	EXPECT_FALSE(loadShader(Backend::D3D12, "Test", ShaderStage::Compute).has_value());
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Test.cs.dxil"), std::string::npos);
}

TEST_F(LoadShader, BackendsWithoutCompiledShadersLogAnError)
{
	for (const Backend backend : { Backend::Auto, Backend::Vulkan, Backend::OpenGL })
		EXPECT_FALSE(loadShader(backend, "Test", ShaderStage::Vertex).has_value());
	ASSERT_EQ(errors.size(), 3u);
	EXPECT_NE(errors[0].find("Auto"), std::string::npos);
	EXPECT_NE(errors[1].find("Vulkan"), std::string::npos);
	EXPECT_NE(errors[2].find("OpenGL"), std::string::npos);
}
