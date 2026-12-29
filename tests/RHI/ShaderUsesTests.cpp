#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/ShaderUses.h"

// What the shaders of a pipeline read together, the same for each backend. No GPU here.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::ShaderBinding;
	using lattice::rhi::ShaderBindingKind;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::ShaderUses;
	using lattice::rhi::usesOf;

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& messages) : _messages(messages) {}
		void write(Level level, Category category, std::string_view message, std::string_view) override
		{
			if (category == Category::Renderer && level >= Level::Warn)
				_messages.emplace_back(message);
		}
	private:
		std::vector<std::string>& _messages;
	};

	class RhiShaderUses : public testing::Test {
	protected:
		void SetUp() override
		{
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
		}
		void TearDown() override { Logger::getInstance().clearSinks(); }

		static ShaderBytecode shader(ShaderStage stage, std::vector<ShaderBinding> bindings)
		{
			ShaderBytecode result;
			result.stage = stage;
			result.bindings = std::move(bindings);
			return result;
		}
		// What a vertex shader with the first binding and a pixel shader with the second use.
		static std::optional<ShaderUses> together(const ShaderBinding& first, const ShaderBinding& second)
		{
			const ShaderBytecode vertex = shader(ShaderStage::Vertex, { first });
			const ShaderBytecode pixel = shader(ShaderStage::Pixel, { second });
			return usesOf(std::array{ &vertex, &pixel }, "Test");
		}
		void expectError(std::string_view text)
		{
			Logger::getInstance().flush();
			ASSERT_EQ(messages.size(), 1u);
			EXPECT_NE(messages.front().find(text), std::string::npos) << messages.front();
			EXPECT_NE(messages.front().find("\"Test\""), std::string::npos) << messages.front();
			messages.clear();
		}

		std::vector<std::string> messages;
	};
}

TEST_F(RhiShaderUses, PutsTheShadersTogether)
{
	const ShaderBytecode vertex = shader(ShaderStage::Vertex, { { ShaderBindingKind::ConstantBuffer, 0, 64 }, { ShaderBindingKind::Buffer, 3, 12 } });
	const ShaderBytecode pixel = shader(ShaderStage::Pixel, { { ShaderBindingKind::ConstantBuffer, 0, 64 }, { ShaderBindingKind::ConstantBuffer, 7, 16 },
		{ ShaderBindingKind::Texture, 1 }, { ShaderBindingKind::TextureCube, 23 }, { ShaderBindingKind::Sampler, 2 } });
	const std::optional<ShaderUses> uses = usesOf(std::array{ &vertex, &pixel }, "Test");
	ASSERT_TRUE(uses.has_value());
	EXPECT_EQ(uses->constantsRead, 0b1000'0001u);
	EXPECT_EQ(uses->constantSizes[0], 64u);
	EXPECT_EQ(uses->constantSizes[1], 0u);
	EXPECT_EQ(uses->constantSizes[7], 16u);
	EXPECT_EQ(uses->buffersRead, 1u << 3);
	EXPECT_EQ(uses->bufferStrides[3], 12u);
	EXPECT_EQ(uses->texturesRead, 1u << 1 | 1u << 23);
	EXPECT_EQ(uses->cubesRead, 1u << 23);
	EXPECT_EQ(uses->samplersRead, 1u << 2);
	EXPECT_EQ(uses->storageBuffersUsed | uses->storageTexturesUsed, 0u);
	EXPECT_TRUE(messages.empty());
}

TEST_F(RhiShaderUses, OnlyAComputeShaderWrites)
{
	const std::vector<ShaderBinding> bindings{ { ShaderBindingKind::StorageBuffer, 0, 8 }, { ShaderBindingKind::StorageTexture, 1 }, { ShaderBindingKind::StorageTextureArray, 2 } };
	const ShaderBytecode compute = shader(ShaderStage::Compute, bindings);
	const std::optional<ShaderUses> uses = usesOf(std::array{ &compute }, "Test");
	ASSERT_TRUE(uses.has_value());
	EXPECT_EQ(uses->storageBuffersUsed, 1u);
	EXPECT_EQ(uses->storageStrides[0], 8u);
	EXPECT_EQ(uses->storageTexturesUsed, 0b110u);
	EXPECT_EQ(uses->cubesWritten, 0b100u);

	const ShaderBytecode pixel = shader(ShaderStage::Pixel, bindings);
	EXPECT_FALSE(usesOf(std::array{ &pixel }, "Test").has_value());
	expectError("only a compute shader can write");
}

TEST_F(RhiShaderUses, TwoShadersMustAgree)
{
	EXPECT_FALSE(together({ ShaderBindingKind::ConstantBuffer, 2, 64 }, { ShaderBindingKind::ConstantBuffer, 2, 32 }));
	expectError("slot b2 is read as 64 bytes by one shader and 32 bytes by the other");
	EXPECT_FALSE(together({ ShaderBindingKind::Buffer, 1, 4 }, { ShaderBindingKind::Buffer, 1, 8 }));
	expectError("slot t1 is read as 4 bytes");
	EXPECT_FALSE(together({ ShaderBindingKind::Buffer, 1, 4 }, { ShaderBindingKind::Texture, 1 }));
	expectError("slot t1 is a texture for one shader and a buffer for the other");
	EXPECT_FALSE(together({ ShaderBindingKind::TextureCube, 5 }, { ShaderBindingKind::Texture, 5 }));
	expectError("slot t5 is a cube for one shader and a flat texture for the other");
	// The same number of two letters: not the same place.
	EXPECT_TRUE(together({ ShaderBindingKind::ConstantBuffer, 1, 64 }, { ShaderBindingKind::Buffer, 1, 4 }));
}

TEST_F(RhiShaderUses, ASlotTooFarIsRefused)
{
	EXPECT_FALSE(together({ ShaderBindingKind::Sampler, 0 }, { ShaderBindingKind::ConstantBuffer, 8, 16 }));
	expectError("its pixel shader reads slot b8, the last slot is b7");
}
