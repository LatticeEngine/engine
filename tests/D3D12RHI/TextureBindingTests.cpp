#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/DescriptorHeaps.h"
#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "Math/Vector.h"
#include "Platform/Window.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Sampler.h"
#include "RHI/Shader.h"
#include "RHI/SwapChain.h"
#include "RHI/Texture.h"

// ADR-0020, step 7: shaders read textures.
//
//   list.setTexture(0, texture)     Texture2D at register(t0)
//   list.setSampler(0, sampler)     SamplerState at register(s0)
//
// Each test draws a textured rectangle, then reads the pixels of the back buffer. The debug layer
// must stay silent. These tests need a GPU that runs Direct3D 12; on a machine without one (CI), they
// are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::AddressMode;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::Filter;
	using lattice::rhi::Format;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::SamplerDesc;
	using lattice::rhi::SamplerHandle;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::TextureLevel;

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

	struct Pixel {
		std::uint8_t r, g, b, a;
		bool operator==(const Pixel&) const = default;
	};
	std::ostream& operator<<(std::ostream& out, const Pixel& p)
	{
		return out << '(' << int(p.r) << ", " << int(p.g) << ", " << int(p.b) << ", " << int(p.a) << ')';
	}

	// Colours made of 0 and 255 only: the same whether they are converted to sRGB or not.
	constexpr Pixel kBlack{ 0, 0, 0, 255 };		// the clear colour
	constexpr Pixel kRed{ 255, 0, 0, 255 };
	constexpr Pixel kGreen{ 0, 255, 0, 255 };
	constexpr Pixel kBlue{ 0, 0, 255, 255 };
	constexpr Pixel kWhite{ 255, 255, 255, 255 };

	struct Vertex {
		float x, y;
		float u, v;
	};
	const std::array<lattice::rhi::VertexAttribute, 2> kLayout{ {
		{ "POSITION", Format::RG32Float, 0 },
		{ "TEXCOORD", Format::RG32Float, 8 },
	} };

	ShaderBytecode load(std::string_view name, ShaderStage stage)
	{
		std::optional<ShaderBytecode> shader = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, name, stage);
		return shader ? std::move(*shader) : ShaderBytecode{};
	}

	SamplerDesc nearest(AddressMode u = AddressMode::Clamp, AddressMode v = AddressMode::Clamp)
	{
		return { Filter::Nearest, Filter::Nearest, u, v };
	}

	class D3D12TextureBinding : public ::testing::Test {
	protected:
		static constexpr std::uint32_t kSize = 64;	// pixels of a side of the area drawn

		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));

			lattice::platform::WindowDesc windowDesc;
			windowDesc.title = "Lattice test";
			windowDesc.width = 320;
			windowDesc.height = 200;
			windowDesc.visible = false;
			window = lattice::platform::Window::create(windowDesc);
			ASSERT_NE(window, nullptr);

			device = lattice::d3d12::Device::create();
			if (device == nullptr)
				GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
			// Missing in Release: the messages are then not checked.
			if (SUCCEEDED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&_messages))))
				_messages->ClearStoredMessages();
			swapChain = device->createSwapChain(*window);
			ASSERT_NE(swapChain, nullptr);
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);

			vertexShader = load("Sampling", ShaderStage::Vertex);
			one = createPipeline(load("Sampling", ShaderStage::Pixel));
			two = createPipeline(load("SamplingTwo", ShaderStage::Pixel));
			ASSERT_FALSE(one.isNull());
			ASSERT_FALSE(two.isNull());
			fullArea = rectangle(1.0f, 1.0f);
			sharp = device->createSampler(nearest());
		}

		void TearDown() override
		{
			if (device != nullptr) {
				device->waitIdle();
				Logger::getInstance().flush();
				for (const std::string& error : errors)
					ADD_FAILURE() << error;
				expectNoDebugMessage();
			}
			_messages.Reset();
			list.reset();
			swapChain.reset();
			device.reset();

			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		void expectNoDebugMessage()
		{
			if (!_messages)
				return;
			for (UINT64 i = 0; i < _messages->GetNumStoredMessages(); ++i) {
				SIZE_T length = 0;
				_messages->GetMessage(i, nullptr, &length);
				std::vector<std::byte> storage(length);
				auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
				_messages->GetMessage(i, message, &length);
				if (message->Severity <= D3D12_MESSAGE_SEVERITY_WARNING)
					ADD_FAILURE() << message->pDescription;
			}
		}

		PipelineHandle createPipeline(const ShaderBytecode& pixelShader)
		{
			lattice::rhi::PipelineDesc desc;
			desc.vertexShader = &vertexShader;
			desc.pixelShader = &pixelShader;
			desc.vertexAttributes = kLayout;
			desc.vertexStride = sizeof(Vertex);
			desc.renderTargetFormat = swapChain->format();
			desc.name = "Texture binding test";
			return device->createPipeline(desc);
		}

		// Two triangles over the whole viewport, whose texture coordinates go from (0, 0), at the top
		// left, to (u, v), at the bottom right.
		BufferHandle rectangle(float u, float v)
		{
			const std::array<Vertex, 6> vertices{ {
				{ -1, 1, 0, 0 }, { 1, 1, u, 0 }, { 1, -1, u, v },
				{ -1, 1, 0, 0 }, { 1, -1, u, v }, { -1, -1, 0, v },
			} };
			lattice::rhi::BufferDesc desc;
			desc.size = sizeof(vertices);
			desc.stride = sizeof(Vertex);
			desc.initialData = vertices.data();
			return device->createBuffer(desc);
		}

		// One vector of pixels per level.
		TextureHandle texture(std::uint32_t width, std::uint32_t height, const std::vector<std::vector<Pixel>>& images, Format format = Format::RGBA8Unorm)
		{
			std::vector<TextureLevel> levels;
			for (const std::vector<Pixel>& image : images)
				levels.push_back({ image.data() });
			lattice::rhi::TextureDesc desc;
			desc.usage = lattice::rhi::TextureUsage::Sampled;
			desc.format = format;
			desc.width = width;
			desc.height = height;
			desc.levels = levels;
			desc.name = "Test image";
			return device->createTexture(desc);
		}
		// One pixel: the same colour everywhere.
		TextureHandle plain(Pixel color, Format format = Format::RGBA8Unorm)
		{
			return texture(1, 1, { { color } }, format);
		}

		// Draws only in the size x size pixels from (x, 0).
		void setArea(std::uint32_t x, std::uint32_t size)
		{
			list->setViewport({ static_cast<float>(x), 0.0f, static_cast<float>(size), static_cast<float>(size) });
			list->setScissor({ static_cast<std::int32_t>(x), 0, size, size });
		}

		// A whole frame, cleared to black, with what record() adds; the pixels it leaves.
		template<typename Record>
		ReadbackData frame(Record record)
		{
			device->beginFrame();
			list->begin();
			const TextureHandle backBuffer = swapChain->currentBackBuffer();
			list->barrier(backBuffer, ResourceState::Present, ResourceState::RenderTarget);
			list->clearRenderTarget(backBuffer, { 0.0f, 0.0f, 0.0f, 1.0f });
			list->setRenderTarget(backBuffer);
			setArea(0, kSize);
			list->setVertexBuffer(fullArea);
			record();
			list->barrier(backBuffer, ResourceState::RenderTarget, ResourceState::CopySource);
			const ReadbackHandle readback = list->readTexture(backBuffer);
			list->barrier(backBuffer, ResourceState::CopySource, ResourceState::Present);
			list->end();
			device->submit(*list);
			swapChain->present();
			device->endFrame();
			device->waitIdle();
			std::optional<ReadbackData> data = device->takeReadback(readback);
			EXPECT_TRUE(data.has_value());
			return data ? std::move(*data) : ReadbackData{};
		}

		// The usual frame: one texture, one sampler, one rectangle.
		ReadbackData show(TextureHandle image, const SamplerDesc& sampler, BufferHandle vertices)
		{
			return frame([&] {
				list->setPipeline(one);
				list->setTexture(0, image);
				list->setSampler(0, device->createSampler(sampler));
				list->setVertexBuffer(vertices);
				list->draw(6);
			});
		}

		static Pixel at(const ReadbackData& data, std::uint32_t x, std::uint32_t y)
		{
			const std::size_t start = (static_cast<std::size_t>(y) * data.width + x) * 4;
			if (start + 4 > data.pixels.size())
				return { 1, 2, 3, 4 };
			const auto byte = [&](std::size_t i) { return std::to_integer<std::uint8_t>(data.pixels[start + i]); };
			return { byte(0), byte(1), byte(2), byte(3) };
		}

		// The one error logged since the last call; empty, and a failure, if there is not exactly one.
		std::string takeError()
		{
			Logger::getInstance().flush();
			EXPECT_EQ(errors.size(), 1u);
			const std::string error = errors.empty() ? std::string() : errors.front();
			errors.clear();
			return error;
		}

		std::vector<std::string> errors;
		std::unique_ptr<lattice::platform::Window> window;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::SwapChain> swapChain;
		std::unique_ptr<lattice::rhi::CommandList> list;
		ShaderBytecode vertexShader;
		PipelineHandle one, two;	// Sampling.ps, SamplingTwo.ps
		BufferHandle fullArea;
		SamplerHandle sharp;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel = Level::Info;
	};
}

// --- What the image looks like ---

TEST_F(D3D12TextureBinding, TheFirstPixelIsAtTheTopLeft)
{
	const TextureHandle image = texture(2, 2, { { kRed, kGreen, kBlue, kWhite } });
	const ReadbackData data = show(image, nearest(), fullArea);
	EXPECT_EQ(at(data, 0, 0), kRed);
	EXPECT_EQ(at(data, 63, 0), kGreen);
	EXPECT_EQ(at(data, 0, 63), kBlue);
	EXPECT_EQ(at(data, 63, 63), kWhite);
	EXPECT_EQ(at(data, 31, 31), kRed);		// Nearest: a sharp limit in the middle
	EXPECT_EQ(at(data, 32, 31), kGreen);
	EXPECT_EQ(at(data, 64, 0), kBlack);		// outside the area drawn
}

TEST_F(D3D12TextureBinding, LinearBlendsNeighbours)
{
	// From black to white between the centres of the two pixels, at x = 16 and x = 48.
	const TextureHandle image = texture(2, 1, { { kBlack, kWhite } }, Format::RGBA8UnormSrgb);
	SamplerDesc smooth;
	smooth.addressU = AddressMode::Clamp;
	const ReadbackData data = show(image, smooth, fullArea);
	EXPECT_EQ(at(data, 2, 10), kBlack);
	EXPECT_EQ(at(data, 61, 10), kWhite);
	// Half of the light is 188 in sRGB: the blend is made on linear values.
	EXPECT_NEAR(at(data, 32, 10).r, 188, 5);
	for (std::uint32_t x = 1; x < kSize; ++x)
		ASSERT_GE(at(data, x, 10).r, at(data, x - 1, 10).r) << x;
}

TEST_F(D3D12TextureBinding, SrgbImagesAreConvertedAndLinearOnesAreNot)
{
	const Pixel grey{ 128, 128, 128, 255 };
	EXPECT_NEAR(at(show(plain(grey, Format::RGBA8UnormSrgb), nearest(), fullArea), 5, 5).r, 128, 1);
	EXPECT_NEAR(at(show(plain(grey, Format::RGBA8Unorm), nearest(), fullArea), 5, 5).r, 188, 1);
}

TEST_F(D3D12TextureBinding, EachAddressModeOutsideTheImage)
{
	// Red then green, over coordinates from 0 to 2: 16 pixels of the screen for each.
	const TextureHandle across = texture(2, 1, { { kRed, kGreen } });
	const TextureHandle down = texture(1, 2, { { kRed, kGreen } });
	const BufferHandle twice = rectangle(2.0f, 2.0f);
	struct Case { AddressMode mode; Pixel third, fourth; };
	for (const Case& c : { Case{ AddressMode::Repeat, kRed, kGreen }, Case{ AddressMode::Clamp, kGreen, kGreen }, Case{ AddressMode::Mirror, kGreen, kRed } }) {
		SCOPED_TRACE(static_cast<int>(c.mode));
		// The other axis has another mode: they must not be swapped.
		const AddressMode other = c.mode == AddressMode::Repeat ? AddressMode::Clamp : AddressMode::Repeat;
		const ReadbackData u = show(across, nearest(c.mode, other), twice);
		EXPECT_EQ(at(u, 8, 8), kRed);
		EXPECT_EQ(at(u, 24, 8), kGreen);
		EXPECT_EQ(at(u, 40, 8), c.third);
		EXPECT_EQ(at(u, 56, 8), c.fourth);
		const ReadbackData v = show(down, nearest(other, c.mode), twice);
		EXPECT_EQ(at(v, 8, 8), kRed);
		EXPECT_EQ(at(v, 8, 24), kGreen);
		EXPECT_EQ(at(v, 8, 40), c.third);
		EXPECT_EQ(at(v, 8, 56), c.fourth);
	}
}

TEST_F(D3D12TextureBinding, TheMipmapFollowsTheSizeOnScreen)
{
	// A 64 x 64 image whose levels each have a colour, drawn smaller and smaller.
	const std::array<Pixel, 4> colors{ kRed, kGreen, kBlue, kWhite };
	std::vector<std::vector<Pixel>> levels;
	for (std::uint32_t level = 0; level < 4; ++level)
		levels.emplace_back((kSize >> level) * (kSize >> level), colors[level]);
	const TextureHandle image = texture(kSize, kSize, levels);

	const ReadbackData data = frame([&] {
		list->setPipeline(one);
		list->setTexture(0, image);
		list->setSampler(0, sharp);
		for (std::uint32_t level = 0; level < 4; ++level) {
			setArea(level * kSize, kSize >> level);
			list->draw(6);
		}
		setArea(256, 2);	// smaller than the last level: it is used
		list->draw(6);
	});
	for (std::uint32_t level = 0; level < 4; ++level)
		EXPECT_EQ(at(data, level * kSize + 1, 1), colors[level]) << level;
	EXPECT_EQ(at(data, 257, 1), kWhite);

	// The bias of the sampler adds to it (ADR-0023, section 7).
	SamplerDesc desc = *device->samplerDesc(sharp);
	for (const int bias : { -1, 1 }) {
		desc.mipBias = static_cast<float>(bias);
		const SamplerHandle biased = device->createSampler(desc);
		const ReadbackData moved = frame([&] {
			list->setPipeline(one);
			list->setTexture(0, image);
			list->setSampler(0, biased);
			setArea(0, kSize >> 1);
			list->draw(6);
		});
		EXPECT_EQ(at(moved, 1, 1), colors[static_cast<std::size_t>(1 + bias)]) << bias;
	}
}

// --- Slots and bindings ---

TEST_F(D3D12TextureBinding, SeveralTexturesAndSamplersAnywhere)
{
	const TextureHandle across = texture(2, 1, { { kRed, kGreen } });
	const std::array<float, 4> extra{ 0.0f, 0.0f, 1.0f, 0.0f };
	const BufferHandle twice = rectangle(2.0f, 2.0f);
	const ReadbackData data = frame([&] {
		list->setPipeline(two);
		list->setConstants(1, extra);
		list->setTexture(1, across);
		list->setTexture(5, across);
		list->setSampler(1, device->createSampler(nearest(AddressMode::Repeat)));
		list->setSampler(3, sharp);
		list->setVertexBuffer(twice);
		list->draw(6);
	});
	// Red repeats (t1, s1), green is clamped (t5, s3), blue is constant (b1).
	EXPECT_EQ(at(data, 8, 8), (Pixel{ 255, 0, 255, 255 }));
	EXPECT_EQ(at(data, 24, 8), (Pixel{ 0, 255, 255, 255 }));
	EXPECT_EQ(at(data, 40, 8), (Pixel{ 255, 255, 255, 255 }));
	EXPECT_EQ(at(data, 56, 8), (Pixel{ 0, 255, 255, 255 }));
}

TEST_F(D3D12TextureBinding, EachDrawKeepsItsTexture)
{
	// The table of a draw is not the one of the next: the GPU runs them after both are recorded.
	const TextureHandle red = plain(kRed);
	const TextureHandle blue = plain(kBlue);
	const ReadbackData data = frame([&] {
		list->setPipeline(one);
		list->setSampler(0, sharp);
		list->setTexture(0, red);
		list->draw(6);
		setArea(64, kSize);
		list->setTexture(0, blue);
		list->draw(6);
		setArea(128, kSize);
		list->setTexture(0, red);
		list->draw(6);
	});
	EXPECT_EQ(at(data, 5, 5), kRed);
	EXPECT_EQ(at(data, 69, 5), kBlue);
	EXPECT_EQ(at(data, 133, 5), kRed);
}

TEST_F(D3D12TextureBinding, TheSamplerCanChangeBetweenTwoDraws)
{
	const TextureHandle across = texture(2, 1, { { kRed, kGreen } });
	const BufferHandle twice = rectangle(2.0f, 1.0f);
	const ReadbackData data = frame([&] {
		list->setPipeline(one);
		list->setTexture(0, across);
		list->setVertexBuffer(twice);
		list->setSampler(0, sharp);
		list->draw(6);
		setArea(64, kSize);
		list->setSampler(0, device->createSampler(nearest(AddressMode::Repeat)));
		list->draw(6);
	});
	EXPECT_EQ(at(data, 40, 5), kGreen);
	EXPECT_EQ(at(data, 64 + 40, 5), kRed);
}

TEST_F(D3D12TextureBinding, BindingsStayAcrossPipelines)
{
	const TextureHandle red = plain(kRed);
	const TextureHandle green = plain(kGreen);
	const std::array<float, 4> extra{};
	const ReadbackData data = frame([&] {
		// All set before any pipeline.
		list->setTexture(0, red);
		list->setTexture(1, red);
		list->setTexture(5, green);
		for (const std::uint32_t slot : { 0u, 1u, 3u })
			list->setSampler(slot, sharp);
		list->setConstants(1, extra);
		list->setPipeline(one);
		list->draw(6);
		setArea(64, kSize);
		list->setPipeline(two);		// another root signature
		list->draw(6);
		setArea(128, kSize);
		list->setPipeline(one);
		list->draw(6);
	});
	EXPECT_EQ(at(data, 5, 5), kRed);
	EXPECT_EQ(at(data, 69, 5), (Pixel{ 255, 255, 0, 255 }));
	EXPECT_EQ(at(data, 133, 5), kRed);
}

TEST_F(D3D12TextureBinding, TwoPipelinesOfOneRootSignatureReadTheirOwnSlots)
{
	// t0 and s0, or t1 and s0 through a copy of the same code whose table has two places too: the
	// tables have the same size, but not the same contents.
	ShaderBytecode pixel = load("Sampling", ShaderStage::Pixel);
	pixel.bindings.push_back({ lattice::rhi::ShaderBindingKind::Texture, 1, 0 });
	const PipelineHandle both = createPipeline(pixel);		// reads t0 and t1
	pixel.bindings.clear();
	pixel.bindings.push_back({ lattice::rhi::ShaderBindingKind::Texture, 1, 0 });
	pixel.bindings.push_back({ lattice::rhi::ShaderBindingKind::Sampler, 0, 0 });
	const PipelineHandle second = createPipeline(pixel);	// announces t1 only: t0 is a null view
	ASSERT_FALSE(both.isNull());
	ASSERT_FALSE(second.isNull());
	const TextureHandle red = plain(kRed);
	const ReadbackData data = frame([&] {
		list->setTexture(0, red);
		list->setTexture(1, red);
		list->setSampler(0, sharp);
		list->setPipeline(second);
		list->draw(6);
		setArea(64, kSize);
		list->setPipeline(both);
		list->draw(6);
	});
	EXPECT_EQ(at(data, 5, 5).r, 0);		// a null view reads zeros
	EXPECT_EQ(at(data, 69, 5), kRed);	// its own table
}

TEST_F(D3D12TextureBinding, WorksForIndexedDraws)
{
	const std::array<std::uint16_t, 6> indices{ 0, 1, 2, 3, 4, 5 };
	lattice::rhi::BufferDesc desc;
	desc.usage = lattice::rhi::BufferUsage::Index;
	desc.size = sizeof(indices);
	desc.stride = sizeof(std::uint16_t);
	desc.initialData = indices.data();
	const BufferHandle indexBuffer = device->createBuffer(desc);
	const TextureHandle red = plain(kRed);
	const ReadbackData data = frame([&] {
		list->setPipeline(one);
		list->setTexture(0, red);
		list->setSampler(0, sharp);
		list->setIndexBuffer(indexBuffer);
		list->drawIndexed(6);
	});
	EXPECT_EQ(at(data, 5, 5), kRed);
}

TEST_F(D3D12TextureBinding, ATextureCreatedDuringTheFrameIsDrawnInIt)
{
	const ReadbackData data = frame([&] {
		list->setPipeline(one);
		list->setTexture(0, plain(kGreen));
		list->setSampler(0, sharp);
		list->draw(6);
	});
	EXPECT_EQ(at(data, 5, 5), kGreen);
}

TEST_F(D3D12TextureBinding, ATextureCanBeDestroyedRightAfterItsDraw)
{
	const ReadbackData data = frame([&] {
		const TextureHandle red = plain(kRed);
		list->setPipeline(one);
		list->setTexture(0, red);
		list->setSampler(0, sharp);
		list->draw(6);
		device->destroy(red);
	});
	EXPECT_EQ(at(data, 5, 5), kRed);
}

TEST_F(D3D12TextureBinding, ManyFramesWithNewTextures)
{
	// The places of the views and of the tables are used again and again.
	for (int i = 0; i < 12; ++i) {
		const Pixel color = i % 3 == 0 ? kRed : i % 3 == 1 ? kGreen : kBlue;
		const TextureHandle image = plain(color);
		EXPECT_EQ(at(show(image, nearest(), fullArea), 5, 5), color) << i;
		device->destroy(image);
	}
}

// --- What is refused ---

TEST_F(D3D12TextureBinding, ADrawWithoutItsTextureIsSkipped)
{
	const ReadbackData data = frame([&] {
		list->setPipeline(one);
		list->setSampler(0, sharp);
		list->draw(6);
	});
	EXPECT_NE(takeError().find("reads t0, and no setTexture"), std::string::npos);
	EXPECT_EQ(at(data, 5, 5), kBlack);
}

TEST_F(D3D12TextureBinding, ADrawWithoutItsSamplerIsSkipped)
{
	const TextureHandle red = plain(kRed);
	const ReadbackData data = frame([&] {
		list->setPipeline(one);
		list->setTexture(0, red);
		list->draw(6);
	});
	EXPECT_NE(takeError().find("reads s0, and no setSampler"), std::string::npos);
	EXPECT_EQ(at(data, 5, 5), kBlack);
}

TEST_F(D3D12TextureBinding, BeginForgetsTheBindings)
{
	const TextureHandle red = plain(kRed);
	EXPECT_EQ(at(show(red, nearest(), fullArea), 5, 5), kRed);
	frame([&] {
		list->setPipeline(one);
		list->draw(6);
	});
	EXPECT_NE(takeError().find("t0"), std::string::npos);
}

TEST_F(D3D12TextureBinding, ATextureReleasedSinceItWasSetSkipsTheDraw)
{
	const TextureHandle red = plain(kRed);
	const ReadbackData data = frame([&] {
		list->setPipeline(one);
		list->setTexture(0, red);
		list->setSampler(0, sharp);
		device->destroy(red);
		device->waitIdle();		// released at once: nothing sent to the GPU uses it
		list->draw(6);
	});
	EXPECT_NE(takeError().find("its texture is destroyed"), std::string::npos);
	EXPECT_EQ(at(data, 5, 5), kBlack);
}

TEST_F(D3D12TextureBinding, RefusesWhatShadersCannotRead)
{
	frame([&] { list->setTexture(0, {}); });
	EXPECT_NE(takeError().find("null or destroyed"), std::string::npos);
	frame([&] { list->setTexture(2, swapChain->currentBackBuffer()); });
	EXPECT_NE(takeError().find("shaders cannot read"), std::string::npos);
	frame([&] { list->setSampler(0, {}); });
	EXPECT_NE(takeError().find("null sampler"), std::string::npos);
}

TEST_F(D3D12TextureBinding, RefusesASlotPastTheLast)
{
	const TextureHandle red = plain(kRed);
	frame([&] { list->setTexture(24, red); });
	EXPECT_NE(takeError().find("the last slot is t23"), std::string::npos);
	frame([&] { list->setSampler(8, sharp); });
	EXPECT_NE(takeError().find("the last slot is s7"), std::string::npos);
}

TEST_F(D3D12TextureBinding, AFullFrameSkipsTheDrawAndTheNextFrameWorks)
{
	const std::array<TextureHandle, 2> images{ plain(kRed), plain(kGreen) };
	const ReadbackData full = frame([&] {
		list->setPipeline(one);
		list->setSampler(0, sharp);
		list->setScissor({ 0, 0, 1, 1 });
		for (std::uint32_t i = 0; i < lattice::d3d12::DescriptorHeaps::kTablePlacesPerFrame; ++i) {
			list->setTexture(0, images[i % 2]);
			list->draw(6);
		}
		setArea(64, kSize);
		list->setTexture(0, images[0]);		// one more place than the frame has
		list->draw(6);
	});
	EXPECT_NE(takeError().find("No place left for the textures"), std::string::npos);
	EXPECT_EQ(at(full, 0, 0), kGreen);
	EXPECT_EQ(at(full, 69, 5), kBlack);
	EXPECT_EQ(at(show(images[0], nearest(), fullArea), 5, 5), kRed);
}
