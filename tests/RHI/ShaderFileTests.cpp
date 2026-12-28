#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "RHI/ShaderFile.h"

// ADR-0018, section 4, ADR-0020, section 8, ADR-0021, section 6, and ADR-0022, section 4: the .shader container, encoded and decoded in memory. Each test passes its
// own source name, so that the logger never folds the errors of two tests into one.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::ShaderBinding;
	using lattice::rhi::ShaderBindingKind;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderFormat;
	using lattice::rhi::ShaderMember;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::ShaderValueType;
	using lattice::rhi::decodeShaderFile;
	using lattice::rhi::encodeShaderFile;
	using lattice::rhi::kMaxConstantBufferSlots;
	using lattice::rhi::kMaxSamplerSlots;
	using lattice::rhi::kMaxStorageSlots;
	using lattice::rhi::kMaxTextureSlots;
	using lattice::rhi::kShaderFileVersion;
	using lattice::rhi::maxSlots;
	using lattice::rhi::registerLetter;
	using lattice::rhi::spirvBinding;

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

		// The same with names: a buffer of 32 bytes and a texture.
		static ShaderBytecode named()
		{
			ShaderBytecode shader = sample();
			shader.bindings = {
				ShaderBinding{ShaderBindingKind::ConstantBuffer, 3, 32, "Material", {
					ShaderMember{"baseColor", ShaderValueType::Float4, 0},
					ShaderMember{"roughness", ShaderValueType::Float, 16},
					ShaderMember{"flags", ShaderValueType::Other, 28},
				}},
				ShaderBinding{ShaderBindingKind::Texture, 0, 0, "baseColorMap", {}},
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
		EXPECT_EQ(encodeShaderFile(sample(), ShaderFormat::DXIL).size(), 16u + 2u * 10u + 5u);

		// Each name and each member adds its own bytes.
		const std::size_t names = 8 + 12;	// Material, baseColorMap
		const std::size_t members = (7 + 9) + (7 + 9) + (7 + 5);
		EXPECT_EQ(encodeShaderFile(named(), ShaderFormat::DXIL).size(), 16u + 2u * 10u + names + members + 5u);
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

	TEST_F(ShaderFile, ABindingIsKindSlotMemberCountSizeAndName)
	{
		const std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		// The second binding starts after the header and the first binding: b3, 256 bytes, no name.
		EXPECT_EQ(byteAt(file, 26), static_cast<std::uint8_t>(ShaderBindingKind::ConstantBuffer));
		EXPECT_EQ(byteAt(file, 27), 3);
		EXPECT_EQ(byteAt(file, 28), 0);		// member count
		EXPECT_EQ(byteAt(file, 29), 0);
		EXPECT_EQ(byteAt(file, 30), 0x00);	// size 0x0100
		EXPECT_EQ(byteAt(file, 31), 0x01);
		EXPECT_EQ(byteAt(file, 32), 0);
		EXPECT_EQ(byteAt(file, 33), 0);
		EXPECT_EQ(byteAt(file, 34), 0);		// name length
		EXPECT_EQ(byteAt(file, 35), 0);
	}

	TEST_F(ShaderFile, AMemberIsTypeOffsetAndName)
	{
		const std::vector<std::byte> file = encodeShaderFile(named(), ShaderFormat::DXIL);
		EXPECT_EQ(byteAt(file, 18), 3);		// the members of the first binding
		EXPECT_EQ(byteAt(file, 24), 8);		// the length of "Material"
		EXPECT_EQ(byteAt(file, 26), 'M');
		EXPECT_EQ(byteAt(file, 33), 'l');
		// The second member starts after baseColor: 34 + 7 + 9.
		EXPECT_EQ(byteAt(file, 50), static_cast<std::uint8_t>(ShaderValueType::Float));
		EXPECT_EQ(byteAt(file, 51), 16);	// offset
		EXPECT_EQ(byteAt(file, 54), 0);
		EXPECT_EQ(byteAt(file, 55), 9);		// the length of "roughness"
		EXPECT_EQ(byteAt(file, 57), 'r');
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
		EXPECT_EQ(decoded->bindings[0].slot, 23);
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

	TEST_F(ShaderFile, BuffersAndStorageRoundTrip)
	{
		ShaderBytecode shader = sample();
		shader.stage = ShaderStage::Compute;
		shader.bindings = {
			ShaderBinding{ShaderBindingKind::Buffer, kMaxTextureSlots - 1, 48, "objects", {}},
			ShaderBinding{ShaderBindingKind::StorageBuffer, 0, 4, "visible", {}},
			ShaderBinding{ShaderBindingKind::StorageTexture, kMaxStorageSlots - 1, 0, "image", {}},
			ShaderBinding{ShaderBindingKind::TextureCube, 5, 0, "sky", {}},
			ShaderBinding{ShaderBindingKind::StorageTextureArray, 3, 0, "faces", {}},
			// The letters do not share their slots.
			ShaderBinding{ShaderBindingKind::Texture, 0, 0, "source", {}},
			ShaderBinding{ShaderBindingKind::ConstantBuffer, 0, 16, "Settings", {}},
			ShaderBinding{ShaderBindingKind::Sampler, 0, 0, "smooth", {}},
		};
		const auto decoded = decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, "storage.shader");
		ASSERT_TRUE(decoded.has_value());
		EXPECT_EQ(decoded->stage, ShaderStage::Compute);
		ASSERT_EQ(decoded->bindings.size(), shader.bindings.size());
		for (std::size_t i = 0; i < shader.bindings.size(); ++i) {
			EXPECT_EQ(decoded->bindings[i].kind, shader.bindings[i].kind) << i;
			EXPECT_EQ(decoded->bindings[i].slot, shader.bindings[i].slot) << i;
			EXPECT_EQ(decoded->bindings[i].size, shader.bindings[i].size) << i;
			EXPECT_EQ(decoded->bindings[i].name, shader.bindings[i].name) << i;
		}
		EXPECT_TRUE(errors.empty());
	}

	TEST_F(ShaderFile, TwoKindsAtTheSameRegisterAreRefused)
	{
		const auto refused = [this](ShaderBindingKind first, ShaderBindingKind second, const char* name, const char* place) {
			errors.clear();
			ShaderBytecode shader = sample();
			shader.bindings = {ShaderBinding{first, 2, 0}, ShaderBinding{second, 2, 0}};
			EXPECT_FALSE(decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, name).has_value());
			ASSERT_EQ(errors.size(), 1u) << name;
			EXPECT_NE(errors[0].find(place), std::string::npos) << errors[0];
		};
		refused(ShaderBindingKind::Texture, ShaderBindingKind::Buffer, "texture-buffer.shader", "t2");
		refused(ShaderBindingKind::Buffer, ShaderBindingKind::Texture, "buffer-texture.shader", "t2");
		refused(ShaderBindingKind::StorageBuffer, ShaderBindingKind::StorageTexture, "storage-both.shader", "u2");
		refused(ShaderBindingKind::Texture, ShaderBindingKind::TextureCube, "texture-cube.shader", "t2");
		refused(ShaderBindingKind::StorageTexture, ShaderBindingKind::StorageTextureArray, "storage-cube.shader", "u2");
	}

	TEST_F(ShaderFile, ABufferOrAStoragePastTheLastSlotIsRefused)
	{
		const auto refused = [this](ShaderBindingKind kind, std::uint32_t slot, const char* name, const char* place) {
			errors.clear();
			ShaderBytecode shader = sample();
			shader.bindings = {ShaderBinding{kind, static_cast<std::uint8_t>(slot), 0}};
			EXPECT_FALSE(decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, name).has_value());
			ASSERT_EQ(errors.size(), 1u) << name;
			EXPECT_NE(errors[0].find(place), std::string::npos) << errors[0];
		};
		refused(ShaderBindingKind::Buffer, kMaxTextureSlots, "t24-buffer.shader", "t24");
		refused(ShaderBindingKind::TextureCube, kMaxTextureSlots, "t24-cube.shader", "t24");
		refused(ShaderBindingKind::StorageTextureArray, kMaxStorageSlots, "u8-cube.shader", "u8");
		refused(ShaderBindingKind::StorageBuffer, kMaxStorageSlots, "u8-buffer.shader", "u8");
		refused(ShaderBindingKind::StorageTexture, kMaxStorageSlots, "u8-texture.shader", "u8");
	}

	TEST_F(ShaderFile, Version4IsRefused)
	{
		std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		file[4] = std::byte{4};
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "version4.shader").has_value());
		ASSERT_EQ(errors.size(), 1u);
		EXPECT_NE(errors[0].find("version4.shader"), std::string::npos);
	}

	TEST_F(ShaderFile, Version3IsRefused)
	{
		std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		file[4] = std::byte{3};
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "version3.shader").has_value());
		ASSERT_EQ(errors.size(), 1u);
		EXPECT_NE(errors[0].find("version3.shader"), std::string::npos);
	}

	TEST_F(ShaderFile, NamesAndMembersRoundTrip)
	{
		const std::optional<ShaderBytecode> decoded =
			decodeShaderFile(encodeShaderFile(named(), ShaderFormat::DXIL), ShaderFormat::DXIL, "named.shader");
		ASSERT_TRUE(decoded.has_value());
		EXPECT_EQ(decoded->code, named().code);
		ASSERT_EQ(decoded->bindings.size(), 2u);
		const ShaderBinding& material = decoded->bindings[0];
		EXPECT_EQ(material.name, "Material");
		ASSERT_EQ(material.members.size(), 3u);
		EXPECT_EQ(material.members[0].name, "baseColor");
		EXPECT_EQ(material.members[0].type, ShaderValueType::Float4);
		EXPECT_EQ(material.members[0].offset, 0u);
		EXPECT_EQ(material.members[1].name, "roughness");
		EXPECT_EQ(material.members[1].type, ShaderValueType::Float);
		EXPECT_EQ(material.members[1].offset, 16u);
		EXPECT_EQ(material.members[2].type, ShaderValueType::Other);
		EXPECT_EQ(material.members[2].offset, 28u);
		EXPECT_EQ(decoded->bindings[1].name, "baseColorMap");
		EXPECT_TRUE(decoded->bindings[1].members.empty());
		EXPECT_TRUE(errors.empty());
	}

	TEST(ShaderValue, Size)
	{
		static_assert(lattice::rhi::valueSize(ShaderValueType::Float3) == 12);
		EXPECT_EQ(lattice::rhi::valueSize(ShaderValueType::Other), 0u);
		EXPECT_EQ(lattice::rhi::valueSize(ShaderValueType::Float), 4u);
		EXPECT_EQ(lattice::rhi::valueSize(ShaderValueType::Float2), 8u);
		EXPECT_EQ(lattice::rhi::valueSize(ShaderValueType::Float4), 16u);
	}

	// --- Decoding: what is refused ---

	TEST_F(ShaderFile, Version2IsRefused)
	{
		// Written before the names.
		std::vector<std::byte> file = encodeShaderFile(sample(), ShaderFormat::DXIL);
		file[4] = std::byte{2};
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "version2.shader").has_value());
		ASSERT_EQ(errors.size(), 1u);
		EXPECT_NE(errors[0].find("rebuild"), std::string::npos);
	}

	TEST_F(ShaderFile, AFileCutAnywhereIsRefused)
	{
		const std::vector<std::byte> file = encodeShaderFile(named(), ShaderFormat::DXIL);
		for (std::size_t size = 0; size < file.size(); ++size) {
			const std::vector<std::byte> cut(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(size));
			EXPECT_FALSE(decodeShaderFile(cut, ShaderFormat::DXIL, "cut" + std::to_string(size)).has_value()) << size;
			EXPECT_EQ(errors.size(), 1u) << size;
			errors.clear();
		}
	}

	TEST_F(ShaderFile, AWrongByteNeverGivesAMemberOutsideItsBuffer)
	{
		// Whatever the byte: refused, or every member can still be written safely.
		const std::vector<std::byte> file = encodeShaderFile(named(), ShaderFormat::DXIL);
		Logger::getInstance().clearSinks();
		for (std::size_t i = 0; i < file.size(); ++i) {
			for (const int value : { 0, 1, 5, 0x7F, 0xFF }) {
				std::vector<std::byte> wrong = file;
				wrong[i] = static_cast<std::byte>(value);
				const std::optional<ShaderBytecode> shader = decodeShaderFile(wrong, ShaderFormat::DXIL, "wrong.shader");
				if (!shader)
					continue;
				for (const ShaderBinding& binding : shader->bindings)
					for (const ShaderMember& member : binding.members)
						EXPECT_LE(std::uint64_t{ member.offset } + lattice::rhi::valueSize(member.type), binding.size) << i << ", " << value;
			}
		}
	}

	TEST_F(ShaderFile, AMemberOutsideItsBufferIsRefused)
	{
		ShaderBytecode shader = named();
		shader.bindings[0].members[1] = ShaderMember{"roughness", ShaderValueType::Float2, 28};	// 28 + 8 > 32
		EXPECT_FALSE(decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, "member1.shader").has_value());
		shader.bindings[0].members[1] = ShaderMember{"roughness", ShaderValueType::Float, 0xFFFFFFFC};	// would wrap around
		EXPECT_FALSE(decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, "member2.shader").has_value());
		ASSERT_EQ(errors.size(), 2u);
		EXPECT_NE(errors[0].find("roughness at byte 28 does not fit in the 32 bytes of Material"), std::string::npos) << errors[0];
	}

	TEST_F(ShaderFile, AMemberOfUnknownTypeIsRefused)
	{
		std::vector<std::byte> file = encodeShaderFile(named(), ShaderFormat::DXIL);
		file[50] = std::byte{5};
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "type.shader").has_value());
		ASSERT_EQ(errors.size(), 1u);
		EXPECT_NE(errors[0].find("roughness of Material has an unknown type 5"), std::string::npos) << errors[0];
	}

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
		EXPECT_FALSE(decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, "t24.shader").has_value());
		shader.bindings = {ShaderBinding{ShaderBindingKind::Sampler, kMaxSamplerSlots, 0}};
		EXPECT_FALSE(decodeShaderFile(encodeShaderFile(shader, ShaderFormat::DXIL), ShaderFormat::DXIL, "s8.shader").has_value());
		ASSERT_EQ(errors.size(), 2u);
		EXPECT_NE(errors[0].find("slot t24, the last slot is t23"), std::string::npos) << errors[0];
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
		file[9] = std::byte{2};	// no format at all
		EXPECT_FALSE(decodeShaderFile(file, ShaderFormat::DXIL, "format.shader").has_value());
		EXPECT_EQ(errors.size(), 1u);
	}

	TEST_F(ShaderFile, TheFileOfAnotherBackendIsRefused)
	{
		const std::vector<std::byte> dxil = encodeShaderFile(sample(), ShaderFormat::DXIL);
		const std::vector<std::byte> spirv = encodeShaderFile(sample(), ShaderFormat::SPIRV);
		EXPECT_FALSE(decodeShaderFile(spirv, ShaderFormat::DXIL, "spirv.shader").has_value());
		EXPECT_FALSE(decodeShaderFile(dxil, ShaderFormat::SPIRV, "dxil.shader").has_value());
		EXPECT_EQ(errors.size(), 2u);
		EXPECT_TRUE(decodeShaderFile(spirv, ShaderFormat::SPIRV, "spirv.shader").has_value());
		EXPECT_EQ(errors.size(), 2u);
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
		file[16] = std::byte{static_cast<std::uint8_t>(ShaderBindingKind::StorageTextureArray) + 1};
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

// --- The binding numbers of Vulkan (ADR-0027, section 6) ---

TEST(SpirvBinding, TheLettersFollowEachOther)
{
	// The numbers of the ADR: CMake gives the same shifts to DXC.
	EXPECT_EQ(spirvBinding(ShaderBindingKind::ConstantBuffer, 0), 0u);
	EXPECT_EQ(spirvBinding(ShaderBindingKind::ConstantBuffer, 7), 7u);
	EXPECT_EQ(spirvBinding(ShaderBindingKind::Texture, 0), 8u);
	EXPECT_EQ(spirvBinding(ShaderBindingKind::Texture, 23), 31u);
	EXPECT_EQ(spirvBinding(ShaderBindingKind::Sampler, 0), 32u);
	EXPECT_EQ(spirvBinding(ShaderBindingKind::Sampler, 7), 39u);
	EXPECT_EQ(spirvBinding(ShaderBindingKind::StorageBuffer, 0), 40u);
	EXPECT_EQ(spirvBinding(ShaderBindingKind::StorageBuffer, 7), 47u);
}

TEST(SpirvBinding, TheKindsOfALetterShareItsNumbers)
{
	EXPECT_EQ(spirvBinding(ShaderBindingKind::Buffer, 3), spirvBinding(ShaderBindingKind::Texture, 3));
	EXPECT_EQ(spirvBinding(ShaderBindingKind::TextureCube, 3), spirvBinding(ShaderBindingKind::Texture, 3));
	EXPECT_EQ(spirvBinding(ShaderBindingKind::StorageTexture, 3), spirvBinding(ShaderBindingKind::StorageBuffer, 3));
	EXPECT_EQ(spirvBinding(ShaderBindingKind::StorageTextureArray, 3), spirvBinding(ShaderBindingKind::StorageBuffer, 3));
}

TEST(SpirvBinding, TwoRegistersNeverHaveTheSameNumber)
{
	std::set<std::uint32_t> numbers;
	for (const ShaderBindingKind kind : { ShaderBindingKind::ConstantBuffer, ShaderBindingKind::Texture, ShaderBindingKind::Sampler, ShaderBindingKind::StorageBuffer })
		for (std::uint32_t slot = 0; slot < maxSlots(kind); ++slot)
			EXPECT_TRUE(numbers.insert(spirvBinding(kind, slot)).second) << registerLetter(kind) << slot;
	EXPECT_EQ(numbers.size(), kMaxConstantBufferSlots + kMaxTextureSlots + kMaxSamplerSlots + kMaxStorageSlots);
}
