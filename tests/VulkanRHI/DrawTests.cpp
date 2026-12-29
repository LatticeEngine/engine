#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "Math/Vector.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Pipeline.h"
#include "RHI/Shader.h"
#include "Vulkan/Buffer.h"
#include "Vulkan/CommandList.h"
#include "Vulkan/Device.h"
#include "Vulkan/MemoryAllocator.h"

// ADR-0027, section 12, step 7: the first draws. They go into a texture, whose pixels are then read one by one.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Vec4;
	using lattice::rhi::Backend;
	using lattice::rhi::BufferDesc;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::BufferUsage;
	using lattice::rhi::CullMode;
	using lattice::rhi::Format;
	using lattice::rhi::PipelineDesc;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::QueueType;
	using lattice::rhi::ResourceState;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::VertexAttribute;
	using lattice::vulkan::Buffer;
	using lattice::vulkan::CommandList;
	using lattice::vulkan::Device;
	using lattice::vulkan::MemoryAllocator;
	using lattice::vulkan::MemoryUse;

	constexpr std::uint32_t kSize = 64;
	const Vec4 kBlue{ 0.0f, 0.0f, 1.0f, 1.0f };

	using Pixel = std::array<int, 3>;	// red, green, blue, from 0 to 255
	constexpr Pixel kBluePixel{ 0, 0, 255 };
	constexpr Pixel kMagentaPixel{ 255, 0, 255 };	// Test.ps.hlsl

	struct Position {
		float x, y, z;
	};
	const std::array<VertexAttribute, 1> kPositions{ { { 0, Format::RGB32Float, 0 } } };

	// Columns.vs.hlsl: a square, from 0 to 1, over the column that each instance gives. A column is 8 pixels wide.
	struct Corner {
		float x, y;
	};
	const std::array<VertexAttribute, 2> kColumns{ { { 0, Format::RG32Float, 0 }, { 1, Format::R32Uint, 0, true } } };
	const std::array<std::uint16_t, 6> kSquare{ 0, 1, 2, 0, 2, 3 };
	const std::vector<Corner> kCorners{ { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };

	// The cbuffers of the Constants shaders. The position is scaled, then moved; the colour is the one of the pixels, plus the
	// first row of the matrix: 1, 0, 0, 0.
	struct Camera {
		float viewProjection[16]{ 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1 };
	};
	struct Object {
		float move[4]{ 0, 0, 0, 0 };
		float scale{ 1.0f };
		float padding[3]{};
	};
	struct Material {
		float color[4]{ -1, 0, 0, 0 };
	};
	constexpr Pixel kGreenPixel{ 0, 255, 0 };
	constexpr Pixel kRedPixel{ 255, 0, 0 };
	const Material kGreen{ { -1, 1, 0, 1 } };
	const Material kRed{ { 0, 0, 0, 1 } };

	struct Image {
		std::vector<std::byte> bytes;
		Pixel at(std::uint32_t x, std::uint32_t y) const
		{
			Pixel pixel{};
			for (std::size_t i = 0; i < 3; ++i)
				pixel[i] = std::to_integer<int>(bytes.at((y * kSize + x) * 4 + i));
			return pixel;
		}
		// How many pixels do not have this colour.
		std::size_t others(const Pixel& color) const
		{
			std::size_t count = 0;
			for (std::uint32_t i = 0; i < kSize * kSize; ++i)
				count += at(i % kSize, i / kSize) != color;
			return count;
		}
	};

	// Keeps the warnings and the errors of the Renderer: in Debug, those of the validation layer too.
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

	class VulkanDraw : public testing::Test {
	protected:
		void SetUp() override
		{
			if (LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
				GTEST_SKIP() << "this machine has no vulkan-1.dll";
			Logger::getInstance().clearSinks();
			Logger::getInstance().addSink(std::make_unique<CaptureSink>(messages));
			device = Device::create();
			ASSERT_NE(device, nullptr);
			memory = std::make_unique<MemoryAllocator>(device->instance(), device->card(), device->logicalDevice());
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);
			createTarget();
		}

		void TearDown() override
		{
			if (device == nullptr)
				return;
			device->waitIdle();
			list.reset();
			device->destroy(target);
			memory.reset();
			device.reset();
			EXPECT_TRUE(messages.empty()) << messages.front();
			Logger::getInstance().clearSinks();
		}

		void createTarget()
		{
			lattice::rhi::TextureDesc desc;
			desc.usage = lattice::rhi::TextureUsage::RenderTarget;
			desc.format = Format::RGBA8UnormSrgb;
			desc.width = kSize;
			desc.height = kSize;
			desc.name = "Test target";
			target = device->createTexture(desc);
			ASSERT_NE(device->texture(target), nullptr);
			texture = *device->texture(target);
		}

		PipelineHandle createPipeline(std::string_view vertexName, std::string_view pixelName, const std::function<void(PipelineDesc&)>& change = {})
		{
			const std::optional<ShaderBytecode> vertex = lattice::rhi::loadShader(Backend::Vulkan, vertexName, ShaderStage::Vertex);
			const std::optional<ShaderBytecode> pixel = lattice::rhi::loadShader(Backend::Vulkan, pixelName, ShaderStage::Pixel);
			EXPECT_TRUE(vertex && pixel);
			if (!vertex || !pixel)
				return {};
			PipelineDesc desc;
			desc.vertexShader = &*vertex;
			desc.pixelShader = &*pixel;
			desc.renderTargetFormat = Format::RGBA8UnormSrgb;
			desc.name = "Test draw";
			if (change)
				change(desc);
			return device->createPipeline(desc);
		}

		template<typename Values>
		BufferHandle createBuffer(BufferUsage usage, const Values& values)
		{
			BufferDesc desc;
			desc.usage = usage;
			desc.size = values.size() * sizeof(values[0]);
			desc.stride = sizeof(values[0]);
			desc.initialData = values.data();
			desc.name = "Test buffer";
			const BufferHandle buffer = device->createBuffer(desc);
			EXPECT_FALSE(buffer.isNull());
			return buffer;
		}

		// Magenta where the positions say.
		PipelineHandle createPositions()
		{
			return createPipeline("Test", "Test", [](PipelineDesc& desc) {
				desc.vertexAttributes = kPositions;
				desc.vertexStride = sizeof(Position);
			});
		}
		PipelineHandle createColumns()
		{
			return createPipeline("Columns", "Columns", [](PipelineDesc& desc) {
				desc.vertexAttributes = kColumns;
				desc.vertexStride = sizeof(Corner);
				desc.instanceStride = sizeof(std::uint32_t);
			});
		}
		PipelineHandle createConstants()
		{
			return createPipeline("Constants", "Constants", [](PipelineDesc& desc) {
				desc.vertexAttributes = kPositions;
				desc.vertexStride = sizeof(Position);
			});
		}
		// The left half of the target.
		BufferHandle createHalf()
		{
			return createBuffer(BufferUsage::Vertex, std::vector<Position>{ { -1, 1, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { -1, 1, 0 }, { 0, -1, 0 }, { -1, -1, 0 } });
		}
		// Which of the 8 columns are drawn, from the left: "x..x....".
		static std::string columnsOf(const Image& image)
		{
			std::string result;
			for (std::uint32_t column = 0; column < 8; ++column)
				result += image.at(column * 8 + 4, 32) == kBluePixel ? '.' : 'x';
			return result;
		}

		// The target, blue, with a viewport and a scissor of its size; whatever record() adds; and its pixels.
		Image draw(const std::function<void()>& record)
		{
			device->beginFrame();
			list->begin();
			list->clearRenderTarget(target, kBlue);
			list->setRenderTarget(target);
			list->setViewport({ 0.0f, 0.0f, static_cast<float>(kSize), static_cast<float>(kSize) });
			list->setScissor({ 0, 0, kSize, kSize });
			record();
			list->barrier(target, ResourceState::RenderTarget, ResourceState::CopySource);
			const lattice::rhi::ReadbackHandle readback = list->readTexture(target);
			list->barrier(target, ResourceState::CopySource, ResourceState::RenderTarget);
			list->end();
			device->submit(*list);
			device->endFrame();
			device->waitIdle();
			std::optional<lattice::rhi::ReadbackData> data = device->takeReadback(readback);
			if (!data) {
				ADD_FAILURE() << "no pixels";
				return {};
			}
			return { std::move(data->pixels) };
		}

		// Records something that must be refused with this error, and draw nothing.
		void expectRefused(std::string_view text, const std::function<void()>& record)
		{
			const Image image = draw(record);
			EXPECT_EQ(messages.size(), 1u);
			EXPECT_NE((messages.empty() ? std::string() : messages.front()).find(text), std::string::npos) << (messages.empty() ? "" : messages.front());
			messages.clear();
			Logger::getInstance().flush();
			EXPECT_EQ(image.others(kBluePixel), 0u);
		}

		std::vector<std::string> messages;
		std::unique_ptr<Device> device;
		std::unique_ptr<MemoryAllocator> memory;
		std::unique_ptr<lattice::rhi::CommandList> list;
		lattice::vulkan::Texture texture;
		TextureHandle target;
	};
}

TEST_F(VulkanDraw, TheFirstTriangle)
{
	const PipelineHandle pipeline = createPipeline("Triangle", "Triangle");
	const Image image = draw([&] {
		list->setPipeline(pipeline);
		list->draw(3);
	});

	// The top is at (32, 16), the base goes from (16, 48) to (48, 48).
	const Pixel top = image.at(32, 18);
	const Pixel right = image.at(46, 47);
	const Pixel left = image.at(17, 47);
	EXPECT_GT(top[0], 240);
	EXPECT_GT(right[1], 235);
	EXPECT_GT(left[2], 235);
	EXPECT_LT(left[0] + left[1], 160);
	const Pixel middle = image.at(32, 37);	// about as much of each
	for (const int channel : middle)
		EXPECT_NEAR(channel, 156, 15);

	// Up is up: nothing around the top, and nothing under the base.
	EXPECT_EQ(image.at(18, 18), kBluePixel);
	EXPECT_EQ(image.at(46, 18), kBluePixel);
	EXPECT_EQ(image.at(32, 13), kBluePixel);
	EXPECT_EQ(image.at(32, 50), kBluePixel);
}

TEST_F(VulkanDraw, OnlyTheFacesThatWeSee)
{
	for (const CullMode mode : { CullMode::None, CullMode::Back, CullMode::Front }) {
		SCOPED_TRACE(static_cast<int>(mode));
		const PipelineHandle pipeline = createPipeline("Triangle", "Triangle", [&](PipelineDesc& desc) { desc.cullMode = mode; });
		const Image image = draw([&] {
			list->setPipeline(pipeline);
			list->draw(3);
		});
		EXPECT_EQ(image.others(kBluePixel) == 0, mode == CullMode::Front);	// it is clockwise: we see its front
	}
}

TEST_F(VulkanDraw, StaysInsideTheScissor)
{
	const PipelineHandle pipeline = createPipeline("FullScreen", "Test");
	Image image = draw([&] {
		list->setPipeline(pipeline);
		list->setScissor({ 10, 20, 20, 5 });
		list->draw(3);
	});
	std::size_t wrong = 0;
	for (std::uint32_t y = 0; y < kSize; ++y)
		for (std::uint32_t x = 0; x < kSize; ++x)
			wrong += image.at(x, y) != (x >= 10 && x < 30 && y >= 20 && y < 25 ? kMagentaPixel : kBluePixel);
	EXPECT_EQ(wrong, 0u);

	// It can go outside the image, on both sides.
	image = draw([&] {
		list->setPipeline(pipeline);
		list->setScissor({ -100, -100, 0xFFFFFFFFu, 0xFFFFFFFFu });
		list->draw(3);
	});
	EXPECT_EQ(image.others(kMagentaPixel), 0u);
}

TEST_F(VulkanDraw, FillsItsViewport)
{
	const PipelineHandle pipeline = createPipeline("Triangle", "Triangle");
	const Image image = draw([&] {
		list->setPipeline(pipeline);
		list->setViewport({ 32.0f, 0.0f, 32.0f, 32.0f });	// the corner at the top right
		list->draw(3);
	});
	EXPECT_NE(image.at(48, 16), kBluePixel);
	EXPECT_GT(image.at(48, 9)[0], 230);
	EXPECT_EQ(image.at(48, 26), kBluePixel);
	EXPECT_EQ(image.at(16, 48), kBluePixel);
}

TEST_F(VulkanDraw, WithoutAScissorNothingIsDrawn)
{
	const PipelineHandle pipeline = createPipeline("FullScreen", "Test");
	const Image image = draw([&] {
		// Another list: the one of draw() has its scissor.
		const std::unique_ptr<lattice::rhi::CommandList> other = device->createCommandList();
		other->begin();
		other->setRenderTarget(target);
		other->setPipeline(pipeline);
		other->draw(3);
		other->end();
		list->end();
		device->submit(*list);
		device->submit(*other);
		device->waitIdle();
		list->begin();
	});
	EXPECT_EQ(image.others(kBluePixel), 0u);
}

TEST_F(VulkanDraw, ClearsAndDrawsKeepTheirOrder)
{
	const PipelineHandle pipeline = createPipeline("FullScreen", "Test");
	const PipelineHandle triangle = createPipeline("Triangle", "Triangle");
	Image image = draw([&] {
		list->setPipeline(pipeline);
		list->draw(3);
		list->clearRenderTarget(target, kBlue);	// over the draw
	});
	EXPECT_EQ(image.others(kBluePixel), 0u);

	image = draw([&] {
		list->setPipeline(triangle);
		list->draw(3);
		// Stops the rendering: the next draw goes on with what is there.
		static_cast<CommandList&>(*list).barrier(texture.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		list->setPipeline(pipeline);
		list->setScissor({ 0, 0, kSize, 32 });
		list->draw(3);
	});
	EXPECT_EQ(image.at(32, 18), kMagentaPixel);
	EXPECT_EQ(image.at(2, 2), kMagentaPixel);
	EXPECT_NE(image.at(32, 40), kBluePixel);	// the rest of the triangle
	EXPECT_EQ(image.at(2, 40), kBluePixel);
}

// ---- Buffers ----------------------------------------------------------------------------------------

TEST_F(VulkanDraw, ReadsItsVertices)
{
	// Two triangles, that fill the left half then the right one of the top.
	const PipelineHandle pipeline = createPositions();
	const BufferHandle vertices = createBuffer(BufferUsage::Vertex, std::vector<Position>{
		{ -1, 1, 0 }, { 0, 1, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 1, 1, 0 }, { 0, 0, 0 } });
	for (const std::uint32_t first : { 0u, 3u }) {
		SCOPED_TRACE(first);
		const Image image = draw([&] {
			list->setPipeline(pipeline);
			list->setVertexBuffer(vertices);
			list->draw(3, first);
		});
		EXPECT_EQ(image.at(4, 4), first == 0 ? kMagentaPixel : kBluePixel);
		EXPECT_EQ(image.at(36, 4), first == 0 ? kBluePixel : kMagentaPixel);
		EXPECT_EQ(image.at(4, 60), kBluePixel);
	}
}

TEST_F(VulkanDraw, ReadsIndicesOf2And4Bytes)
{
	// A first vertex far away, which baseVertex jumps over; a first index that names it, which firstIndex jumps over.
	const PipelineHandle pipeline = createPositions();
	const BufferHandle vertices = createBuffer(BufferUsage::Vertex, std::vector<Position>{
		{ 50, 50, 0 }, { -1, 1, 0 }, { 0, 1, 0 }, { 0, 0, 0 }, { -1, 0, 0 } });
	const BufferHandle narrow = createBuffer(BufferUsage::Index, std::vector<std::uint16_t>{ 9, 0, 1, 2, 0, 2, 3 });
	const BufferHandle wide = createBuffer(BufferUsage::Index, std::vector<std::uint32_t>{ 9, 0, 1, 2, 0, 2, 3 });
	for (const BufferHandle indices : { narrow, wide }) {
		const Image image = draw([&] {
			list->setPipeline(pipeline);
			list->setVertexBuffer(vertices);
			list->setIndexBuffer(indices);
			list->drawIndexed(6, 1, 1);
		});
		std::size_t wrong = 0;
		for (std::uint32_t y = 0; y < kSize; ++y)
			for (std::uint32_t x = 0; x < kSize; ++x)
				wrong += image.at(x, y) != (x < 32 && y < 32 ? kMagentaPixel : kBluePixel);
		EXPECT_EQ(wrong, 0u);
	}
}

TEST_F(VulkanDraw, OneDrawMakesSeveralInstances)
{
	const PipelineHandle pipeline = createColumns();
	const BufferHandle corners = createBuffer(BufferUsage::Vertex, kCorners);
	const BufferHandle indices = createBuffer(BufferUsage::Index, kSquare);
	const std::vector<std::uint32_t> columns{ 0, 3, 4, 7 };
	for (const BufferUsage usage : { BufferUsage::Vertex, BufferUsage::Storage }) {
		SCOPED_TRACE(static_cast<int>(usage));
		const BufferHandle instances = createBuffer(usage, columns);
		const auto drawn = [&](std::uint32_t count, std::uint32_t first) {
			return columnsOf(draw([&] {
				list->setPipeline(pipeline);
				list->setVertexBuffer(corners);
				list->setIndexBuffer(indices);
				list->setInstanceBuffer(instances);
				list->drawIndexed(6, 0, 0, count, first);
			}));
		};
		EXPECT_EQ(drawn(4, 0), "x..xx..x");
		EXPECT_EQ(drawn(2, 1), "...xx...");
		EXPECT_EQ(drawn(0, 0), "........");
	}
}

TEST_F(VulkanDraw, ReadsTheInstancesThatTheListHasJustWritten)
{
	const PipelineHandle pipeline = createColumns();
	const BufferHandle corners = createBuffer(BufferUsage::Vertex, kCorners);
	const BufferHandle indices = createBuffer(BufferUsage::Index, kSquare);
	const BufferHandle instances = createBuffer(BufferUsage::Storage, std::vector<std::uint32_t>{ 0, 1 });
	const std::array<std::uint32_t, 2> others{ 5, 6 };
	const Image image = draw([&] {
		list->setPipeline(pipeline);
		list->setVertexBuffer(corners);
		list->setIndexBuffer(indices);
		list->setInstanceBuffer(instances);
		list->drawIndexed(6, 0, 0, 1);	// opens a rendering, which the barrier closes
		list->barrier(instances, ResourceState::ShaderRead, ResourceState::CopyDest);
		list->updateBuffer(instances, 0, others.data(), sizeof(others));
		list->barrier(instances, ResourceState::CopyDest, ResourceState::ShaderRead);
		list->drawIndexed(6, 0, 0, 2);	// all that was set is still set
	});
	EXPECT_EQ(columnsOf(image), "x....xx.");
}

TEST_F(VulkanDraw, AMissingBarrierOnTheInstancesIsAnErrorInDebug)
{
	if constexpr (!lattice::rhi::kChecksStates)
		GTEST_SKIP() << "Release builds do not check the states";
	const PipelineHandle pipeline = createColumns();
	const BufferHandle corners = createBuffer(BufferUsage::Vertex, kCorners);
	const BufferHandle indices = createBuffer(BufferUsage::Index, kSquare);
	const BufferHandle instances = createBuffer(BufferUsage::Storage, std::vector<std::uint32_t>{ 0, 1 });
	// Recorded and never sent.
	list->begin();
	list->setRenderTarget(target);
	list->setPipeline(pipeline);
	list->setVertexBuffer(corners);
	list->setIndexBuffer(indices);
	list->setInstanceBuffer(instances);
	list->barrier(instances, ResourceState::ShaderRead, ResourceState::CopyDest);
	list->drawIndexed(6);
	list->end();
	ASSERT_EQ(messages.size(), 1u);
	EXPECT_NE(messages.front().find("Test buffer"), std::string::npos) << messages.front();
	messages.clear();
}

TEST_F(VulkanDraw, WrongBuffersAreLoggedAndNothingIsDrawn)
{
	const PipelineHandle positions = createPositions();
	const PipelineHandle columns = createColumns();
	const BufferHandle vertices = createBuffer(BufferUsage::Vertex, std::vector<Position>{ { -1, 1, 0 }, { 3, 1, 0 }, { -1, -3, 0 } });
	const BufferHandle corners = createBuffer(BufferUsage::Vertex, kCorners);
	const BufferHandle indices = createBuffer(BufferUsage::Index, kSquare);
	const BufferHandle instances = createBuffer(BufferUsage::Vertex, std::vector<std::uint32_t>{ 0, 1, 2 });

	expectRefused("reads a vertex buffer, and none", [&] { list->setPipeline(positions); list->draw(3); });
	expectRefused("a vertex is 12 bytes for the pipeline, and 8", [&] { list->setPipeline(positions); list->setVertexBuffer(corners); list->draw(3); });
	expectRefused("3 vertices from vertex 1, the vertex buffer has only 3", [&] { list->setPipeline(positions); list->setVertexBuffer(vertices); list->draw(3, 1); });
	expectRefused("2 vertices from vertex 4294967295", [&] { list->setPipeline(positions); list->setVertexBuffer(vertices); list->draw(2, 0xFFFFFFFFu); });

	const auto withColumns = [&](std::string_view text, const std::function<void()>& record) {
		expectRefused(text, [&] {
			list->setPipeline(columns);
			list->setVertexBuffer(corners);
			list->setIndexBuffer(indices);
			record();
		});
	};
	withColumns("no setInstanceBuffer set it", [&] { list->drawIndexed(6); });
	withColumns("no setInstanceBuffer set it", [&] { list->draw(3); });
	withColumns("an instance is 4 bytes for the pipeline, and 8", [&] { list->setInstanceBuffer(corners); list->drawIndexed(6); });
	withColumns("3 instances from instance 1, the instance buffer has only 3", [&] { list->setInstanceBuffer(instances); list->drawIndexed(6, 0, 0, 3, 1); });
	withColumns("2 instances from instance 4294967295", [&] { list->setInstanceBuffer(instances); list->drawIndexed(6, 0, 0, 2, 0xFFFFFFFFu); });
	withColumns("null or destroyed instance buffer", [&] { list->setInstanceBuffer({}); });
	withColumns("not a vertex or storage buffer", [&] { list->setInstanceBuffer(indices); });
}

// ---- Constants --------------------------------------------------------------------------------------

TEST_F(VulkanDraw, EachDrawHasItsConstants)
{
	const PipelineHandle pipeline = createConstants();
	const BufferHandle half = createHalf();
	const Image image = draw([&] {
		list->setConstants(0, Camera{});	// before the pipeline: it stays
		list->setPipeline(pipeline);
		list->setVertexBuffer(half);
		Material material = kGreen;
		list->setConstants(2, Object{});
		list->setConstants(5, material);
		material = kRed;					// already copied
		list->draw(6);
		Object right;
		right.move[0] = 1.0f;
		right.scale = 1.0f;
		list->setConstants(2, right);
		list->setConstants(5, material);
		list->draw(6);
	});
	EXPECT_EQ(image.at(4, 32), kGreenPixel);
	EXPECT_EQ(image.at(31, 60), kGreenPixel);
	EXPECT_EQ(image.at(32, 4), kRedPixel);
	EXPECT_EQ(image.at(60, 32), kRedPixel);
	EXPECT_EQ(image.others(kBluePixel), std::size_t{ kSize * kSize });
}

TEST_F(VulkanDraw, ConstantsGoOnInAnotherPage)
{
	// More than two pages of 1 MiB. One draw in the first, one in the last, and the constants of slot 0 stay in the first.
	const PipelineHandle pipeline = createConstants();
	const BufferHandle half = createHalf();
	const Image image = draw([&] {
		list->setPipeline(pipeline);
		list->setVertexBuffer(half);
		list->setConstants(0, Camera{});
		list->setConstants(2, Object{});
		list->setConstants(5, kGreen);
		list->draw(6);
		const std::vector<std::byte> large(64 * 1024);
		for (int i = 0; i < 40; ++i)
			list->setConstants(5, large.data(), static_cast<std::uint32_t>(large.size()));
		Object right;
		right.move[0] = 1.0f;
		list->setConstants(2, right);
		list->setConstants(5, kRed);
		list->draw(6);
	});
	EXPECT_GE(device->constants().pageCount(), 3u);
	EXPECT_EQ(image.at(4, 32), kGreenPixel);
	EXPECT_EQ(image.at(60, 32), kRedPixel);
}

TEST_F(VulkanDraw, ManyDrawsAndPipelinesInOneList)
{
	// Each change of pipeline takes a set: more than one pool holds. Every other draw is on the right.
	const std::array<PipelineHandle, 2> pipelines{ createConstants(), createConstants() };
	const PipelineHandle plain = createPositions();
	const BufferHandle half = createHalf();
	const Image image = draw([&] {
		list->setVertexBuffer(half);
		list->setConstants(0, Camera{});
		for (std::uint32_t i = 0; i < 1000; ++i) {
			Object object;
			object.move[0] = static_cast<float>(i % 2);
			list->setConstants(2, object);
			list->setConstants(5, i < 998 ? Material{} : (i % 2 == 0 ? kGreen : kRed));
			list->setPipeline(pipelines[i % 2]);
			list->draw(6);
			if (i == 500) {
				list->setPipeline(plain);	// reads no constants
				list->draw(6);
			}
		}
	});
	EXPECT_EQ(image.at(4, 32), kGreenPixel);
	EXPECT_EQ(image.at(60, 32), kRedPixel);
}

TEST_F(VulkanDraw, ConstantsThatAreMissingAreLoggedAndNothingIsDrawn)
{
	const PipelineHandle pipeline = createConstants();
	const BufferHandle half = createHalf();
	const auto withPipeline = [&](std::string_view text, const std::function<void()>& record) {
		expectRefused(text, [&] {
			list->setPipeline(pipeline);
			list->setVertexBuffer(half);
			list->setConstants(0, Camera{});
			record();
		});
	};
	withPipeline("reads b2, and no setConstants set it", [&] { list->draw(6); });
	withPipeline("reads 32 bytes at b2, setConstants set only 16", [&] { list->setConstants(2, kRed); list->draw(6); });
	withPipeline("slot b8: the last slot is b7", [&] { list->setConstants(8, kRed); });
	withPipeline("slot b1 from a null pointer", [&] { list->setConstants(1, nullptr, 16); });
}

namespace {
	int setCount = 0;
	PFN_vkAllocateDescriptorSets allocateSets = nullptr;
	VKAPI_ATTR VkResult VKAPI_CALL countSets(VkDevice native, const VkDescriptorSetAllocateInfo* info, VkDescriptorSet* set)
	{
		++setCount;
		return allocateSets(native, info, set);
	}
}

TEST_F(VulkanDraw, ANewSetOnlyWhenATextureOrASamplerChanges)
{
	const auto plain = [&](std::uint32_t color) {
		const lattice::rhi::TextureLevel level{ &color };
		lattice::rhi::TextureDesc desc;
		desc.usage = lattice::rhi::TextureUsage::Sampled;
		desc.format = Format::RGBA8Unorm;
		desc.width = 1;
		desc.height = 1;
		desc.levels = { &level, 1 };
		return device->createTexture(desc);
	};
	const TextureHandle red = plain(0xFF0000FF);
	const TextureHandle green = plain(0xFF00FF00);
	const lattice::rhi::SamplerHandle smooth = device->createSampler({});
	const lattice::rhi::SamplerHandle sharp = device->createSampler({ lattice::rhi::Filter::Nearest });
	const PipelineHandle pipeline = createPipeline("FullScreen", "Sampling");

	lattice::vulkan::Functions& table = const_cast<lattice::vulkan::Functions&>(device->instance().functions());
	allocateSets = table.vkAllocateDescriptorSets;
	table.vkAllocateDescriptorSets = countSets;
	setCount = 0;
	const Image image = draw([&] {
		list->setPipeline(pipeline);
		list->setTexture(0, red);
		list->setSampler(0, smooth);
		list->draw(3);
		list->setTexture(0, red);		// the same
		list->setTexture(5, green);		// the shader does not read it
		list->setPipeline(pipeline);
		list->draw(3);
		EXPECT_EQ(setCount, 1);
		list->setSampler(0, sharp);
		list->draw(3);
		EXPECT_EQ(setCount, 2);
		list->setTexture(0, green);
		list->setScissor({ 0, 0, kSize / 2, kSize });
		list->draw(3);
		EXPECT_EQ(setCount, 3);
	});
	table.vkAllocateDescriptorSets = allocateSets;
	EXPECT_EQ(image.at(10, 32), kGreenPixel);
	EXPECT_EQ(image.at(50, 32), kRedPixel);		// the set of these draws did not change
}

TEST_F(VulkanDraw, ADepthTargetIsDrawnThenRead)
{
	const auto createDepth = [&](std::uint32_t width, std::uint32_t height) {
		lattice::rhi::TextureDesc desc;
		desc.usage = lattice::rhi::TextureUsage::DepthTarget;
		desc.format = Format::D32Float;
		desc.width = width;
		desc.height = height;
		desc.name = "Test depth";
		return device->createTexture(desc);
	};
	const TextureHandle depth = createDepth(kSize, kSize);
	const auto withDepth = [](PipelineDesc& desc) {
		desc.vertexAttributes = kPositions;
		desc.vertexStride = sizeof(Position);
		desc.depthFormat = Format::D32Float;
	};
	const PipelineHandle positions = createPipeline("Test", "Test", withDepth);
	const PipelineHandle copy = createPipeline("FullScreen", "Sampling");
	const lattice::rhi::SamplerHandle sharp = device->createSampler({ lattice::rhi::Filter::Nearest, lattice::rhi::Filter::Nearest });
	// The left half, as near as possible.
	const BufferHandle half = createBuffer(BufferUsage::Vertex, std::vector<Position>{ { -1, 1, 1 }, { 0, 1, 1 }, { 0, -1, 1 }, { -1, 1, 1 }, { 0, -1, 1 }, { -1, -1, 1 } });

	const Image image = draw([&] {
		list->clearDepth(depth);
		list->setRenderTarget(target, depth);
		list->setPipeline(positions);
		list->setVertexBuffer(half);
		list->draw(6);
		list->barrier(depth, ResourceState::DepthWrite, ResourceState::ShaderRead);
		list->setRenderTarget(target);
		list->setPipeline(copy);
		list->setTexture(0, depth);
		list->setSampler(0, sharp);
		list->draw(3);
		list->barrier(depth, ResourceState::ShaderRead, ResourceState::DepthWrite);
	});
	EXPECT_EQ(image.at(10, 32), kRedPixel);		// 1, in the red channel
	EXPECT_EQ(image.at(50, 32), (Pixel{ 0, 0, 0 }));

	// A smaller one: only the area that both have is drawn. The viewport must not go past it.
	const TextureHandle small = createDepth(kSize / 2, kSize / 4);
	const Image corner = draw([&] {
		list->clearDepth(small);
		list->setRenderTarget(target, small);
		list->setScissor({ 0, 0, kSize / 2, kSize / 4 });
		list->setPipeline(positions);
		list->setVertexBuffer(half);
		list->draw(6);
	});
	EXPECT_EQ(corner.at(10, 10), kMagentaPixel);
	EXPECT_EQ(corner.at(10, 40), kBluePixel);
}

TEST_F(VulkanDraw, WhatIsMissingIsLoggedAndNothingIsDrawn)
{
	const PipelineHandle pipeline = createPipeline("FullScreen", "Test");
	const PipelineHandle otherFormat = createPipeline("FullScreen", "Test", [](PipelineDesc& desc) { desc.renderTargetFormat = Format::RGBA16Float; });
	const PipelineHandle withDepth = createPipeline("FullScreen", "Test", [](PipelineDesc& desc) { desc.depthFormat = Format::D32Float; });
	const PipelineHandle withResources = createPipeline("FullScreen", "Textured");

	expectRefused("no pipeline is set", [&] { list->draw(3); });
	expectRefused("null or destroyed pipeline", [&] { list->setPipeline({}); });
	expectRefused("Render target is a null or destroyed texture", [&] { list->setRenderTarget({}); });
	expectRefused("not a depth target", [&] { list->setRenderTarget(target, target); });
	expectRefused("another renderTargetFormat", [&] { list->setPipeline(otherFormat); list->draw(3); });
	expectRefused("no depth target is set", [&] { list->setPipeline(withDepth); list->draw(3); });
	expectRefused("no setTexture set it", [&] { list->setPipeline(withResources); list->setConstants(0, std::array<float, 64>{}); list->draw(3); });
	expectRefused("starts from vertex 1", [&] { list->setPipeline(pipeline); list->draw(3, 1); });

	// begin() forgets the pipeline and the target of the list before.
	list->begin();
	list->setPipeline(pipeline);
	list->draw(3);
	list->end();
	ASSERT_EQ(messages.size(), 1u);
	EXPECT_NE(messages.front().find("no render target is set"), std::string::npos);
	messages.clear();
}

TEST_F(VulkanDraw, AListOfTheComputeQueueCannotDraw)
{
	const PipelineHandle pipeline = createPipeline("FullScreen", "Test");
	const std::unique_ptr<lattice::rhi::CommandList> compute = device->createCommandList(QueueType::Compute);
	ASSERT_NE(compute, nullptr);
	compute->begin();
	compute->setRenderTarget(target);
	compute->setViewport({ 0.0f, 0.0f, 64.0f, 64.0f });
	compute->setScissor({ 0, 0, 64, 64 });
	compute->setPipeline(pipeline);
	compute->draw(3);
	compute->setVertexBuffer({});
	compute->setIndexBuffer({});
	compute->setInstanceBuffer({});
	compute->drawIndexed(3);
	compute->end();
	EXPECT_EQ(messages.size(), 9u);
	for (const std::string& message : messages)
		EXPECT_NE(message.find("compute queue cannot draw"), std::string::npos) << message;
	messages.clear();
}
