#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "Math/Vector.h"
#include "RHI/CommandList.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"
#include "Renderer/GeometryBuffers.h"
#include "Renderer/Mesh.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"
#include "../D3D12RHI/ReadBuffer.h"

// ADR-0021, step 4: the meshes of the Renderer; ADR-0024, step 1: the buffers they share.
//
//   MeshHandle cube = renderer.createMesh(makeCube(), "Cube");
//   renderer.mesh(cube)      its buffers and its box, or nullptr
//   renderer.destroy(cube);
//
// These tests need a GPU that runs Direct3D 12; on a machine without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::GeometryBuffers;
	using lattice::renderer::Mesh;
	using lattice::renderer::MeshData;
	using lattice::renderer::MeshHandle;
	using lattice::renderer::Renderer;
	using lattice::renderer::Vertex;
	using lattice::renderer::makeCube;
	using lattice::renderer::makePlane;
	using lattice::renderer::makeSphere;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::ShaderBytecode;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::TextureHandle;
	using lattice::tests::readBuffer;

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

	// The value of a 16-bit float. Enough for these tests: no infinity, no NaN.
	float fromHalf(std::uint16_t half)
	{
		const int exponent = (half >> 10) & 0x1F;
		const float mantissa = static_cast<float>(half & 0x3FF) / 1024.0f;
		const float value = exponent == 0 ? std::ldexp(mantissa, -14) : std::ldexp(1.0f + mantissa, exponent - 15);
		return (half & 0x8000) != 0 ? -value : value;
	}

	// Pixel (x, y) of an RGBA16Float image.
	Vec4 pixelAt(const ReadbackData& data, std::uint32_t x, std::uint32_t y)
	{
		std::uint16_t half[4];
		std::memcpy(half, data.pixels.data() + (static_cast<std::size_t>(y) * data.width + x) * 8, sizeof(half));
		return Vec4(fromHalf(half[0]), fromHalf(half[1]), fromHalf(half[2]), fromHalf(half[3]));
	}

	ShaderBytecode load(std::string_view name, ShaderStage stage)
	{
		std::optional<ShaderBytecode> shader = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, name, stage);
		return shader ? std::move(*shader) : ShaderBytecode{};
	}

	class D3D12Mesh : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));

			device = lattice::d3d12::Device::create();
			if (device == nullptr)
				GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);
			renderer = std::make_unique<Renderer>(*device);
			// Missing in Release: the messages are then not checked.
			if (SUCCEEDED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&_messages))))
				_messages->ClearStoredMessages();
		}

		void TearDown() override
		{
			renderer.reset();
			if (device != nullptr) {
				device->waitIdle();
				Logger::getInstance().flush();
				for (const std::string& error : errors)
					ADD_FAILURE() << error;
				expectNoDebugMessage();
			}
			_messages.Reset();
			list.reset();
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

		// One error, about what, and forgets it.
		void expectError(std::string_view what)
		{
			Logger::getInstance().flush();
			ASSERT_EQ(errors.size(), 1u);
			EXPECT_NE(errors[0].find(what), std::string::npos) << errors[0];
			errors.clear();
		}

		void expectRefused(const MeshData& data, std::string_view what)
		{
			EXPECT_TRUE(renderer->createMesh(data, "Refused").isNull());
			expectError(what);
		}

		// The bytes of mesh on the GPU, which must be idle, are those of data.
		void expectContents(const Mesh& mesh, const MeshData& data)
		{
			ASSERT_EQ(mesh.vertexCount, data.vertices.size());
			ASSERT_EQ(mesh.indexCount, data.indices.size());
			const std::vector<std::byte> vertices = readBuffer(device->nativeDevice(), *device->buffer(mesh.vertices)->resource.Get());
			const std::vector<std::byte> indices = readBuffer(device->nativeDevice(), *device->buffer(mesh.indices)->resource.Get());
			EXPECT_EQ(std::memcmp(vertices.data() + mesh.firstVertex * sizeof(Vertex), data.vertices.data(), data.vertices.size() * sizeof(Vertex)), 0);
			EXPECT_EQ(std::memcmp(indices.data() + mesh.firstIndex * sizeof(std::uint32_t), data.indices.data(), data.indices.size() * sizeof(std::uint32_t)), 0);
		}

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
		std::unique_ptr<Renderer> renderer;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel{ Level::Info };
	};
}

// --- Creation ---

TEST_F(D3D12Mesh, HasItsBuffersAndItsBox)
{
	const MeshHandle handle = renderer->createMesh(makeCube(2.0f), "Cube");
	ASSERT_FALSE(handle.isNull());
	const Mesh* mesh = renderer->mesh(handle);
	ASSERT_NE(mesh, nullptr);
	EXPECT_EQ(mesh->indexCount, 36u);
	EXPECT_EQ(mesh->bounds.min, Vec3(-1.0f, -1.0f, -1.0f));
	EXPECT_EQ(mesh->bounds.max, Vec3(1.0f, 1.0f, 1.0f));

	EXPECT_EQ(mesh->vertexCount, 24u);

	const lattice::d3d12::Buffer* vertices = device->buffer(mesh->vertices);
	ASSERT_NE(vertices, nullptr);
	EXPECT_EQ(vertices->stride, 48u);	// 12 floats (ADR-0026, section 4)
	const lattice::d3d12::Buffer* indices = device->buffer(mesh->indices);
	ASSERT_NE(indices, nullptr);
	EXPECT_EQ(indices->stride, 4u);	// 32 bits
}

TEST_F(D3D12Mesh, ANameIsOptional)
{
	EXPECT_FALSE(renderer->createMesh(makePlane()).isNull());
}

TEST_F(D3D12Mesh, RefusesDataThatCannotBeDrawn)
{
	expectRefused({}, "0 vertices and 0 indices");

	MeshData data = makePlane();
	data.indices.clear();
	expectRefused(data, "4 vertices and 0 indices");

	data = makePlane();
	data.indices.pop_back();
	expectRefused(data, "5 indices");

	data = makePlane();
	data.indices[4] = 4;
	expectRefused(data, "index 4 is past its 4 vertices");

	data = makePlane();
	data.vertices[2].position.y = std::numeric_limits<float>::quiet_NaN();
	expectRefused(data, "vertex 2 is not a finite number");
	data.vertices[2].position.y = std::numeric_limits<float>::infinity();
	expectRefused(data, "vertex 2 is not a finite number");
}

// --- Handles ---

TEST_F(D3D12Mesh, ADestroyedMeshIsNoLongerFound)
{
	const MeshHandle first = renderer->createMesh(makeCube());
	const MeshHandle other = renderer->createMesh(makePlane());
	renderer->destroy(first);
	EXPECT_EQ(renderer->mesh(first), nullptr);
	EXPECT_NE(renderer->mesh(other), nullptr);

	// Its slot is used again: the old handle does not reach the new mesh.
	const MeshHandle second = renderer->createMesh(makeSphere());
	EXPECT_EQ(second.index, first.index);
	EXPECT_EQ(renderer->mesh(first), nullptr);
	EXPECT_NE(renderer->mesh(second), nullptr);
}

TEST_F(D3D12Mesh, TheNullHandleIsNoMesh)
{
	EXPECT_EQ(renderer->mesh({}), nullptr);
	renderer->destroy(MeshHandle{});	// nothing, and no error
}

TEST_F(D3D12Mesh, DestroyingTwiceIsAnError)
{
	const MeshHandle handle = renderer->createMesh(makeCube());
	renderer->destroy(handle);
	renderer->destroy(handle);
	expectError("no longer exists");
}

// --- The shared buffers (ADR-0024, section 2) ---

TEST_F(D3D12Mesh, MeshesShareTheirBuffers)
{
	const Mesh cube = *renderer->mesh(renderer->createMesh(makeCube()));
	const Mesh plane = *renderer->mesh(renderer->createMesh(makePlane()));
	EXPECT_EQ(plane.vertices, cube.vertices);
	EXPECT_EQ(plane.indices, cube.indices);
	EXPECT_EQ(plane.firstVertex, cube.firstVertex + 24u);
	EXPECT_EQ(plane.firstIndex, cube.firstIndex + 36u);
	device->waitIdle();
	expectContents(cube, makeCube());
	expectContents(plane, makePlane());
}

TEST_F(D3D12Mesh, APlaceIsUsedAgainOnlyOnceNoFrameReadsIt)
{
	const MeshHandle handle = renderer->createMesh(makeCube());
	const Mesh first = *renderer->mesh(handle);
	renderer->destroy(handle);
	const Mesh early = *renderer->mesh(renderer->createMesh(makeCube(2.0f)));
	EXPECT_NE(early.firstVertex, first.firstVertex);	// a frame in flight may still read it
	device->waitIdle();
	const Mesh late = *renderer->mesh(renderer->createMesh(makeCube(3.0f)));
	EXPECT_EQ(late.firstVertex, first.firstVertex);
	EXPECT_EQ(late.firstIndex, first.firstIndex);
	device->waitIdle();
	expectContents(early, makeCube(2.0f));
	expectContents(late, makeCube(3.0f));
}

TEST_F(D3D12Mesh, TheRendererReleasesTheSharedBuffers)
{
	const MeshHandle destroyed = renderer->createMesh(makeCube());
	const Mesh mesh = *renderer->mesh(renderer->createMesh(makePlane()));
	renderer->destroy(destroyed);
	renderer.reset();
	device->waitIdle();
	EXPECT_EQ(device->buffer(mesh.vertices), nullptr);
	EXPECT_EQ(device->buffer(mesh.indices), nullptr);
}

TEST_F(D3D12Mesh, ABlockIsAddedWhenTheOthersAreFull)
{
	GeometryBuffers geometry(*device, { 50, 100 });	// two cubes: 48 vertices, 72 indices
	std::array<Mesh, 3> meshes;
	for (std::size_t i = 0; i < meshes.size(); ++i)
		ASSERT_TRUE(geometry.add(makeCube(static_cast<float>(i + 1)), "Cube", meshes[i]));
	EXPECT_EQ(geometry.blockCount(), 2u);
	EXPECT_EQ(meshes[1].vertices, meshes[0].vertices);
	EXPECT_NE(meshes[2].vertices, meshes[0].vertices);

	// The room left in the first block is still used: 2 vertices are not enough, whatever the indices.
	Mesh plane;
	ASSERT_TRUE(geometry.add(makePlane(), "Plane", plane));
	EXPECT_EQ(plane.vertices, meshes[2].vertices);

	// A block without meshes stays, for the next ones.
	geometry.remove(meshes[0]);
	geometry.remove(meshes[1]);
	EXPECT_EQ(geometry.blockCount(), 2u);
	device->waitIdle();
	expectContents(meshes[2], makeCube(3.0f));
	Mesh again;
	ASSERT_TRUE(geometry.add(makeCube(), "Cube", again));
	EXPECT_EQ(again.vertices, meshes[0].vertices);
	EXPECT_EQ(again.firstVertex, 0u);
	device->waitIdle();
	expectContents(again, makeCube());
}

TEST_F(D3D12Mesh, ABlockThatLacksIndicesGivesItsVerticesBack)
{
	GeometryBuffers geometry(*device, { 100, 40 });	// vertices for four cubes, indices for one
	Mesh first;
	Mesh second;
	ASSERT_TRUE(geometry.add(makeCube(), "Cube", first));
	ASSERT_TRUE(geometry.add(makeCube(), "Cube", second));
	EXPECT_NE(second.vertices, first.vertices);

	MeshData triangle;
	triangle.vertices.resize(76);	// all the vertices left in the first block
	triangle.indices = { 0, 1, 2 };
	Mesh third;
	ASSERT_TRUE(geometry.add(triangle, "Triangle", third));
	EXPECT_EQ(third.vertices, first.vertices);
	EXPECT_EQ(geometry.blockCount(), 2u);
}

TEST_F(D3D12Mesh, AMeshLargerThanABlockHasItsOwn)
{
	GeometryBuffers geometry(*device, { 50, 100 });
	Mesh cube;
	Mesh sphere;
	ASSERT_TRUE(geometry.add(makeCube(), "Cube", cube));
	ASSERT_TRUE(geometry.add(makeSphere(), "Sphere", sphere));
	EXPECT_EQ(geometry.blockCount(), 2u);
	device->waitIdle();
	expectContents(sphere, makeSphere());

	geometry.remove(sphere);
	EXPECT_EQ(geometry.blockCount(), 1u);
	EXPECT_NE(device->buffer(sphere.vertices), nullptr);	// a frame in flight may still read it
	device->waitIdle();
	EXPECT_EQ(device->buffer(sphere.vertices), nullptr);
	EXPECT_NE(device->buffer(cube.vertices), nullptr);
}

// --- Drawn ---

TEST_F(D3D12Mesh, ASphereIsDrawnFromOutside)
{
	// A sphere that fills the target, seen from the front with the back faces culled and no depth: if
	// the winding were wrong, its other half would show.
	constexpr std::uint32_t kSize = 64;
	const std::array<lattice::rhi::VertexAttribute, 3> layout{ {
		{ "POSITION", Format::RGB32Float, offsetof(Vertex, position) },
		{ "NORMAL", Format::RGB32Float, offsetof(Vertex, normal) },
		{ "TEXCOORD", Format::RG32Float, offsetof(Vertex, uv) },
	} };
	const ShaderBytecode vertexShader = load("Normals", ShaderStage::Vertex);
	const ShaderBytecode pixelShader = load("Normals", ShaderStage::Pixel);
	lattice::rhi::PipelineDesc pipelineDesc;
	pipelineDesc.vertexShader = &vertexShader;
	pipelineDesc.pixelShader = &pixelShader;
	pipelineDesc.vertexAttributes = layout;
	pipelineDesc.vertexStride = sizeof(Vertex);
	pipelineDesc.renderTargetFormat = Format::RGBA16Float;
	const lattice::rhi::PipelineHandle pipeline = device->createPipeline(pipelineDesc);
	ASSERT_FALSE(pipeline.isNull());

	lattice::rhi::TextureDesc targetDesc;
	targetDesc.usage = lattice::rhi::TextureUsage::RenderTarget;
	targetDesc.format = Format::RGBA16Float;
	targetDesc.width = kSize;
	targetDesc.height = kSize;
	const TextureHandle target = device->createTexture(targetDesc);
	ASSERT_FALSE(renderer->createMesh(makeCube(), "Before").isNull());	// so that the sphere does not start at 0
	const Mesh mesh = *renderer->mesh(renderer->createMesh(makeSphere(1.0f, 64, 32), "Sphere"));

	device->beginFrame();
	list->begin();
	list->clearRenderTarget(target, targetDesc.clearColor);
	list->setRenderTarget(target);
	list->setViewport({ 0.0f, 0.0f, static_cast<float>(kSize), static_cast<float>(kSize) });
	list->setScissor({ 0, 0, kSize, kSize });
	list->setPipeline(pipeline);
	list->setVertexBuffer(mesh.vertices);
	list->setIndexBuffer(mesh.indices);
	list->drawIndexed(mesh.indexCount, mesh.firstIndex, static_cast<std::int32_t>(mesh.firstVertex));
	list->barrier(target, ResourceState::RenderTarget, ResourceState::CopySource);
	const ReadbackHandle readback = list->readTexture(target);
	list->end();
	device->submit(*list);
	device->endFrame();
	device->waitIdle();
	const std::optional<ReadbackData> data = device->takeReadback(readback);
	ASSERT_TRUE(data.has_value());

	for (std::uint32_t row = 0; row < kSize; ++row) {
		for (std::uint32_t column = 0; column < kSize; ++column) {
			const float x = (static_cast<float>(column) + 0.5f) / kSize * 2.0f - 1.0f;
			const float y = 1.0f - (static_cast<float>(row) + 0.5f) / kSize * 2.0f;
			const float distance = std::sqrt(x * x + y * y);
			const Vec4 pixel = pixelAt(*data, column, row);
			if (distance > 1.0f) {
				EXPECT_EQ(pixel, targetDesc.clearColor) << column << ", " << row;
			}
			else if (distance < 0.95f) {	// the edge is made of straight lines
				EXPECT_NEAR(pixel.x, x, 0.02f) << column << ", " << row;
				EXPECT_NEAR(pixel.y, y, 0.02f) << column << ", " << row;
				EXPECT_NEAR(pixel.z, -std::sqrt(1.0f - distance * distance), 0.02f) << column << ", " << row;
			}
		}
	}
	// The image: its middle at the front, u to the right.
	EXPECT_LT(pixelAt(*data, 16, 32).w, 0.5f);
	EXPECT_GT(pixelAt(*data, 48, 32).w, 0.5f);
}
