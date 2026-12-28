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
#include "Support/DeviceTest.h"

// ADR-0021, step 4: the meshes of the Renderer; ADR-0024, step 1: the buffers they share.
//
//   MeshHandle cube = renderer.createMesh(makeCube(), "Cube");
//   renderer.mesh(cube)      its buffers and its box, or nullptr
//   renderer.destroy(cube);
//
// These tests run on each backend.

namespace {
	using lattice::tests::bytesOf;
	using lattice::tests::DeviceTest;
	using lattice::tests::exists;
	using lattice::Logger;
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

	class GpuMesh : public DeviceTest {
	protected:
		void SetUp() override
		{
			DeviceTest::SetUp();
			if (list == nullptr)
				return;
			renderer = std::make_unique<Renderer>(*device);
		}

		void TearDown() override
		{
			renderer.reset();
			DeviceTest::TearDown();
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
			const std::vector<std::byte> vertices = bytesOf(*device, mesh.vertices);
			const std::vector<std::byte> indices = bytesOf(*device, mesh.indices);
			EXPECT_EQ(std::memcmp(vertices.data() + mesh.firstVertex * sizeof(Vertex), data.vertices.data(), data.vertices.size() * sizeof(Vertex)), 0);
			EXPECT_EQ(std::memcmp(indices.data() + mesh.firstIndex * sizeof(std::uint32_t), data.indices.data(), data.indices.size() * sizeof(std::uint32_t)), 0);
		}

		std::unique_ptr<Renderer> renderer;
	};
}

// --- Creation ---

TEST_P(GpuMesh, HasItsBuffersAndItsBox)
{
	const MeshHandle handle = renderer->createMesh(makeCube(2.0f), "Cube");
	ASSERT_FALSE(handle.isNull());
	const Mesh* mesh = renderer->mesh(handle);
	ASSERT_NE(mesh, nullptr);
	EXPECT_EQ(mesh->indexCount, 36u);
	EXPECT_EQ(mesh->bounds.min, Vec3(-1.0f, -1.0f, -1.0f));
	EXPECT_EQ(mesh->bounds.max, Vec3(1.0f, 1.0f, 1.0f));

	EXPECT_EQ(mesh->vertexCount, 24u);

	static_assert(sizeof(Vertex) == 48);	// 12 floats (ADR-0026, section 4)
	EXPECT_TRUE(exists(*device, mesh->vertices));
	EXPECT_TRUE(exists(*device, mesh->indices));
}

TEST_P(GpuMesh, ANameIsOptional)
{
	EXPECT_FALSE(renderer->createMesh(makePlane()).isNull());
}

TEST_P(GpuMesh, RefusesDataThatCannotBeDrawn)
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

TEST_P(GpuMesh, ADestroyedMeshIsNoLongerFound)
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

TEST_P(GpuMesh, TheNullHandleIsNoMesh)
{
	EXPECT_EQ(renderer->mesh({}), nullptr);
	renderer->destroy(MeshHandle{});	// nothing, and no error
}

TEST_P(GpuMesh, DestroyingTwiceIsAnError)
{
	const MeshHandle handle = renderer->createMesh(makeCube());
	renderer->destroy(handle);
	renderer->destroy(handle);
	expectError("no longer exists");
}

// --- The shared buffers (ADR-0024, section 2) ---

TEST_P(GpuMesh, MeshesShareTheirBuffers)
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

TEST_P(GpuMesh, APlaceIsUsedAgainOnlyOnceNoFrameReadsIt)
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

TEST_P(GpuMesh, TheRendererReleasesTheSharedBuffers)
{
	const MeshHandle destroyed = renderer->createMesh(makeCube());
	const Mesh mesh = *renderer->mesh(renderer->createMesh(makePlane()));
	renderer->destroy(destroyed);
	renderer.reset();
	device->waitIdle();
	EXPECT_FALSE(exists(*device, mesh.vertices));
	EXPECT_FALSE(exists(*device, mesh.indices));
}

TEST_P(GpuMesh, ABlockIsAddedWhenTheOthersAreFull)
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

TEST_P(GpuMesh, ABlockThatLacksIndicesGivesItsVerticesBack)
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

TEST_P(GpuMesh, AMeshLargerThanABlockHasItsOwn)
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
	EXPECT_TRUE(exists(*device, sphere.vertices));	// a frame in flight may still read it
	device->waitIdle();
	EXPECT_FALSE(exists(*device, sphere.vertices));
	EXPECT_TRUE(exists(*device, cube.vertices));
}

// --- Drawn ---

TEST_P(GpuMesh, ASphereIsDrawnFromOutside)
{
	// A sphere that fills the target, seen from the front with the back faces culled and no depth: if
	// the winding were wrong, its other half would show.
	constexpr std::uint32_t kSize = 64;
	const std::array<lattice::rhi::VertexAttribute, 3> layout{ {
		{ 0, Format::RGB32Float, offsetof(Vertex, position) },
		{ 1, Format::RGB32Float, offsetof(Vertex, normal) },
		{ 2, Format::RG32Float, offsetof(Vertex, uv) },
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

LATTICE_TEST_ON_EACH_BACKEND(GpuMesh);
