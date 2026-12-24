#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/ShaderFile.h"

// ADR-0018, section 4, and ADR-0020, section 8: the .shader container, encoded and decoded in memory. Each test passes its
// own source name, so that the logger never folds the errors of two tests into one.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::ShaderBinding;
	using lattice::rhi::ShaderBindingKind;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderFormat;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::decodeShaderFile;
	using lattice::rhi::encodeShaderFile;
	using lattice::rhi::kMaxConstantBufferSlots;
	using lattice::rhi::kMaxSamplerSlots;
	using lattice::rhi::kMaxTextureSlots;
	using lattice::rhi::kShaderFileVersion;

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
	class ShaderFile : public ::testing::Test {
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

		// A pixel shader with two constant buffers and five bytes of "bytecode".
		static ShaderBytecode sample()
		{
			ShaderBytecode shader;
			shader.stage = ShaderStage::Pixel;
			shader.code = {std::byte{0x44}, std::byte{0x58}, std::byte{0x42}, std::byte{0x43}, std::byte{0xFF}};
			shader.bindings = {
				ShaderBinding{ShaderBindingKind::ConstantBuffer, 0, 64},
				ShaderBinding{ShaderBindingKind::ConstantBuffer, 3, 256},
			};
			return shader;
		}

		static std::uint8_t byteAt(const std::vector<std::byte>& file, std::size_t index)
		{
			return std::to_integer<std::uint8_t>(file[index]);
		}

		std::vector<std::string> errors;

	private:
		Level _previousLevel{Level::Info};
	};

	// --- Encoding: the exact layout ---

	TEST_F(ShaderFile, TheFileSizeIsTheHeaderTheBindingsAndTheBytecode)
	{
		EXPECT_EQ(encodeShaderFile(sample(), ShaderFormat::DXIL).size(), 16u + 2u * 8u + 5u);
	}

	TEST_F(ShaderFile, TheFileStartsWithTheMagic)
	{
		const std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		EXPECT_EQ(byteAt(file, 0), 'L');
		EXPECT_EQ(byteAt(file, 1), 'T');
		EXPECT_EQ(byteAt(file, 2), 'S');
		EXPECT_EQ(byteAt(file, 3), 'H');
	}

	TEST_F(ShaderFile, TheHeaderFieldsAreLittleEndian)
	{
		ShaderBytecode shader = sample();
		shader.code.assign(0x0102, std::byte{0});
		const std::vector<std::byte> file = encodeShaderFile(shader, ShaderFormat::DXIL);

		EXPECT_EQ(byteAt(file, 4), kShaderFileVersion & 0xFF);	// version, low byte first
		EXPECT_EQ(byteAt(file, 7), 0);
		EXPECT_EQ(byteAt(file, 8), static_cast<std::uint8_t>(ShaderStage::Pixel));
		EXPECT_EQ(byteAt(file, 9), static_cast<std::uint8_t>(ShaderFormat::DXIL));
		EXPECT_EQ(byteAt(file, 10), 2);		// binding count
		EXPECT_EQ(byteAt(file, 11), 0);
		EXPECT_EQ(byteAt(file, 12), 0x02);	// bytecode size 0x0102
		EXPECT_EQ(byteAt(file, 13), 0x01);
		EXPECT_EQ(byteAt(file, 14), 0);
		EXPECT_EQ(byteAt(file, 15), 0);
	}

	TEST_F(ShaderFile, ABindingIsKindSlotReservedAndSize)
	{
		const std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		// The second binding starts after the header and the first binding: b3, 256 bytes.
		EXPECT_EQ(byteAt(file, 24), static_cast<std::uint8_t>(ShaderBindingKind::ConstantBuffer));
		EXPECT_EQ(byteAt(file, 25), 3);
		EXPECT_EQ(byteAt(file, 26), 0);
		EXPECT_EQ(byteAt(file, 27), 0);
		EXPECT_EQ(byteAt(file, 28), 0x00);
		EXPECT_EQ(byteAt(file, 29), 0x01);
		EXPECT_EQ(byteAt(file, 30), 0);
		EXPECT_EQ(byteAt(file, 31), 0);
	}

	TEST_F(ShaderFile, TheBytecodeComesLastUnchanged)
	{
		const std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		const std::vector<std::byte> tail(file.end() - 5, file.end());
		EXPECT_EQ(tail, sample().code);
	}

	// --- Round trip ---

	TEST_F(ShaderFile, DecodingGivesBackWhatWasEncoded)
	{
		const std::optional<ShaderBytecode> shader =
			decodeShaderFile(encodeShaderFile(sample(), ShaderFormat::DXIL), ShaderFormat::DXIL, "roundtrip.shader");
		ASSERT_TRUE(shader.has_value());
		EXPECT_EQ(shader->stage, ShaderStage::Pixel);
		EXPECT_EQ(shader->code, sample().code);
		ASSERT_EQ(shader->bindings.size(), 2u);
		EXPECT_EQ(shader->bindings[0].kind, ShaderBindingKind::ConstantBuffer);
		EXPECT_EQ(shader->bindings[0].slot, 0);
		EXPECT_EQ(shader->bindings[0].size, 64u);
		EXPECT_EQ(shader->bindings[1].slot, 3);
		EXPECT_EQ(shader->bindings[1].size, 256u);
		EXPECT_TRUE(errors.empty());
	}

	TEST_F(ShaderFile, AShaderWithoutBindingsRoundTrips)
	{
		ShaderBytecode shader = sample();
		shader.stage = ShaderStage::Vertex;
		shader.bindings.clear();
		const std::optional<ShaderBytecode> decoded =
			decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, "nobindings.shader");
		ASSERT_TRUE(decoded.has_value());
		EXPECT_EQ(decoded->stage, ShaderStage::Vertex);
		EXPECT_TRUE(decoded->bindings.empty());
		EXPECT_EQ(decoded->code, shader.code);
	}

	TEST_F(ShaderFile, TheLastSlotIsAccepted)
	{
		ShaderBytecode shader = sample();
		shader.bindings = {ShaderBinding{ShaderBindingKind::ConstantBuffer, kMaxConstantBufferSlots - 1, 16}};
		EXPECT_TRUE(decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, "lastslot.shader").has_value());
		EXPECT_TRUE(errors.empty());
	}

	TEST_F(ShaderFile, TexturesAndSamplersRoundTrip)
	{
		ShaderBytecode shader = sample();
		shader.bindings = {
			ShaderBinding{ShaderBindingKind::Texture, kMaxTextureSlots - 1, 0},
			ShaderBinding{ShaderBindingKind::Sampler, kMaxSamplerSlots - 1, 0},
		};
		const std::optional<ShaderBytecode> decoded =
			decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, "textures.shader");
		ASSERT_TRUE(decoded.has_value());
		ASSERT_EQ(decoded->bindings.size(), 2u);
		EXPECT_EQ(decoded->bindings[0].kind, ShaderBindingKind::Texture);
		EXPECT_EQ(decoded->bindings[0].slot, 15);
		EXPECT_EQ(decoded->bindings[0].size, 0u);
		EXPECT_EQ(decoded->bindings[1].kind, ShaderBindingKind::Sampler);
		EXPECT_EQ(decoded->bindings[1].slot, 7);
		EXPECT_TRUE(errors.empty());
	}

	TEST_F(ShaderFile, EachKindHasItsOwnSlots)
	{
		ShaderBytecode shader = sample();
		shader.bindings = {
			ShaderBinding{ShaderBindingKind::ConstantBuffer, 0, 16},
			ShaderBinding{ShaderBindingKind::Texture, 0, 0},
			ShaderBinding{ShaderBindingKind::Sampler, 0, 0},
		};
		EXPECT_TRUE(decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, "kinds.shader").has_value());
		EXPECT_TRUE(errors.empty());
	}

	// --- Decoding: what is refused ---

	TEST_F(ShaderFile, Version1IsRefused)
	{
		// Written before textures: the message says to build the shaders again.
		std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		file[4] = std::byte{1};
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "version1.shader").has_value());
		ASSERT_EQ(errors.size(), 1u);
		EXPECT_NE(errors[0].find("rebuild"), std::string::npos);
	}

	TEST_F(ShaderFile, ATextureOrASamplerPastTheLastSlotIsRefused)
	{
		ShaderBytecode shader = sample();
		shader.bindings = {ShaderBinding{ShaderBindingKind::Texture, kMaxTextureSlots, 0}};
		EXPECT_FALSE(decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, "t16.shader").has_value());
		shader.bindings = {ShaderBinding{ShaderBindingKind::Sampler, kMaxSamplerSlots, 0}};
		EXPECT_FALSE(decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, "s8.shader").has_value());
		ASSERT_EQ(errors.size(), 2u);
		EXPECT_NE(errors[0].find("slot t16, the last slot is t15"), std::string::npos) << errors[0];
		EXPECT_NE(errors[1].find("slot s8, the last slot is s7"), std::string::npos) << errors[1];
	}

	TEST_F(ShaderFile, TheSameTextureSlotTwiceIsRefused)
	{
		ShaderBytecode shader = sample();
		shader.bindings = {ShaderBinding{ShaderBindingKind::Texture, 3, 0}, ShaderBinding{ShaderBindingKind::Texture, 3, 0}};
		EXPECT_FALSE(decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, "t3.shader").has_value());
		ASSERT_EQ(errors.size(), 1u);
		EXPECT_NE(errors[0].find("t3"), std::string::npos) << errors[0];
	}

	TEST_F(ShaderFile, AFileSmallerThanTheHeaderIsRefused)
	{
		std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		file.resize(15);
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "tiny.shader").has_value());
		ASSERT_EQ(errors.size(), 1u);
		EXPECT_NE(errors[0].find("tiny.shader"), std::string::npos);
	}

	TEST_F(ShaderFile, AnEmptyFileIsRefused)
	{
		EXPECT_FALSE(decodeShaderFile({}, ShaderFormat::DXIL, "empty.shader").has_value());
		EXPECT_EQ(errors.size(), 1u);
	}

	TEST_F(ShaderFile, AWrongMagicIsRefused)
	{
		std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		file[0] = std::byte{'D'};	// a raw DXIL container starts with "DXBC"
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "magic.shader").has_value());
		ASSERT_EQ(errors.size(), 1u);
		EXPECT_NE(errors[0].find("magic.shader"), std::string::npos);
	}

	TEST_F(ShaderFile, AnUnknownVersionIsRefused)
	{
		std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		file[4] = std::byte{static_cast<std::uint8_t>(kShaderFileVersion + 1)};
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "version.shader").has_value());
		ASSERT_EQ(errors.size(), 1u);
		EXPECT_NE(errors[0].find("version.shader"), std::string::npos);
	}

	TEST_F(ShaderFile, AnUnknownStageIsRefused)
	{
		std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		file[8] = std::byte{3};
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "stage.shader").has_value());
		EXPECT_EQ(errors.size(), 1u);
	}

	TEST_F(ShaderFile, AnotherFormatThanTheExpectedOneIsRefused)
	{
		std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		file[9] = std::byte{1};	// not DXIL
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "format.shader").has_value());
		EXPECT_EQ(errors.size(), 1u);
	}

	TEST_F(ShaderFile, ATruncatedBytecodeIsRefused)
	{
		std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		file.pop_back();
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "truncated.shader").has_value());
		ASSERT_EQ(errors.size(), 1u);
		EXPECT_NE(errors[0].find("truncated.shader"), std::string::npos);
	}

	TEST_F(ShaderFile, BytesAfterTheBytecodeAreRefused)
	{
		std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		file.push_back(std::byte{0});
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "trailing.shader").has_value());
		EXPECT_EQ(errors.size(), 1u);
	}

	TEST_F(ShaderFile, ABindingCountLargerThanTheFileIsRefused)
	{
		std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		file[10] = std::byte{0xFF};
		file[11] = std::byte{0xFF};
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "count.shader").has_value());
		EXPECT_EQ(errors.size(), 1u);
	}

	TEST_F(ShaderFile, AnUnknownBindingKindIsRefused)
	{
		std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		file[16] = std::byte{7};
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "kind.shader").has_value());
		EXPECT_EQ(errors.size(), 1u);
	}

	TEST_F(ShaderFile, ASlotPastTheLastOneIsRefused)
	{
		ShaderBytecode shader = sample();
		shader.bindings = {ShaderBinding{ShaderBindingKind::ConstantBuffer, kMaxConstantBufferSlots, 16}};
		EXPECT_FALSE(decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, "slot.shader").has_value());
		ASSERT_EQ(errors.size(), 1u);
		EXPECT_NE(errors[0].find("b8"), std::string::npos);
	}

	TEST_F(ShaderFile, TheSameSlotTwiceIsRefused)
	{
		ShaderBytecode shader = sample();
		shader.bindings = {
			ShaderBinding{ShaderBindingKind::ConstantBuffer, 2, 16},
			ShaderBinding{ShaderBindingKind::ConstantBuffer, 2, 32},
		};
		EXPECT_FALSE(decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, "twice.shader").has_value());
		ASSERT_EQ(errors.size(), 1u);
		EXPECT_NE(errors[0].find("b2"), std::string::npos);
	}
}
