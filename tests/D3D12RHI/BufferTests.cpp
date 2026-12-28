#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "D3D12/Buffer.h"
#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "RHI/Buffer.h"
#include "RHI/Device.h"
#include "ReadBuffer.h"

// ADR-0016, step 5: the buffers of the D3D12 backend. They live in video memory (ADR-0020), so the
// tests ask the GPU for a copy to read what createBuffer put there. These tests need a GPU that
// runs Direct3D 12; on a machine without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::BufferDesc;
	using lattice::rhi::BufferHandle;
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

	// The triangle's vertices: a position and a colour, 6 floats.
	struct Vertex {
		float position[3];
		float color[3];
	};
	const std::array<Vertex, 3> kTriangle{ {
		{ {  0.0f,  0.5f, 0.0f }, { 1.0f, 0.0f, 0.0f } },
		{ {  0.5f, -0.5f, 0.0f }, { 0.0f, 1.0f, 0.0f } },
		{ { -0.5f, -0.5f, 0.0f }, { 0.0f, 0.0f, 1.0f } },
	} };

	BufferDesc triangleDesc()
	{
		BufferDesc desc;
		desc.size = sizeof(kTriangle);
		desc.stride = sizeof(Vertex);
		desc.initialData = kTriangle.data();
		desc.name = "Test triangle";
		return desc;
	}

	// A D3D12 device and the Renderer errors of the test.
	class D3D12Buffer : public ::testing::Test {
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
		}

		void TearDown() override
		{
			device.reset();
			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		// The bytes of the buffer in video memory, once its data has been copied.
		std::vector<std::byte> readBack(BufferHandle handle)
		{
			device->waitIdle();
			return readBuffer(device->nativeDevice(), *device->buffer(handle)->resource.Get());
		}

		std::unique_ptr<lattice::d3d12::Device> device;
		std::vector<std::string> errors;

	private:
		Level _previousLevel{ Level::Info };
	};
}

TEST_F(D3D12Buffer, CreateReturnsAHandleOfTheDevice)
{
	const BufferHandle handle = device->createBuffer(triangleDesc());
	ASSERT_FALSE(handle.isNull());
	ASSERT_NE(device->buffer(handle), nullptr);
	EXPECT_NE(device->buffer(handle)->resource, nullptr);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Buffer, KeepsItsSizeAndStride)
{
	const BufferHandle handle = device->createBuffer(triangleDesc());
	ASSERT_FALSE(handle.isNull());
	EXPECT_EQ(device->buffer(handle)->size, sizeof(kTriangle));
	EXPECT_EQ(device->buffer(handle)->stride, sizeof(Vertex));
}

TEST_F(D3D12Buffer, RemembersItsUsage)
{
	const std::array<std::uint16_t, 3> values{ 0, 1, 2 };
	BufferDesc desc;
	desc.usage = lattice::rhi::BufferUsage::Index;
	desc.size = sizeof(values);
	desc.stride = 2;
	desc.initialData = values.data();
	EXPECT_EQ(device->buffer(device->createBuffer(desc))->usage, lattice::rhi::BufferUsage::Index);
	EXPECT_EQ(device->buffer(device->createBuffer(triangleDesc()))->usage, lattice::rhi::BufferUsage::Vertex);
}

TEST_F(D3D12Buffer, CopiesTheInitialData)
{
	const BufferHandle handle = device->createBuffer(triangleDesc());
	ASSERT_FALSE(handle.isNull());
	const std::vector<std::byte> bytes = readBack(handle);
	ASSERT_EQ(bytes.size(), sizeof(kTriangle));
	EXPECT_EQ(std::memcmp(bytes.data(), kTriangle.data(), sizeof(kTriangle)), 0);
}

TEST_F(D3D12Buffer, WithoutInitialDataIsCreatedAnyway)
{
	BufferDesc desc = triangleDesc();
	desc.initialData = nullptr;
	const BufferHandle handle = device->createBuffer(desc);
	EXPECT_FALSE(handle.isNull());
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Buffer, WithoutANameIsCreatedAnyway)
{
	BufferDesc desc = triangleDesc();
	desc.name = {};
	EXPECT_FALSE(device->createBuffer(desc).isNull());
}

TEST_F(D3D12Buffer, OfSizeZeroIsAnError)
{
	BufferDesc desc = triangleDesc();
	desc.size = 0;
	EXPECT_TRUE(device->createBuffer(desc).isNull());
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Test triangle"), std::string::npos);
}

TEST_F(D3D12Buffer, OverFourGigabytesIsAnError)
{
	BufferDesc desc = triangleDesc();
	desc.size = std::uint64_t{ UINT32_MAX } + 1;
	desc.initialData = nullptr;
	EXPECT_TRUE(device->createBuffer(desc).isNull());
	EXPECT_EQ(errors.size(), 1u);
}

TEST_F(D3D12Buffer, TwoBuffersHaveTwoHandles)
{
	const BufferHandle a = device->createBuffer(triangleDesc());
	const BufferHandle b = device->createBuffer(triangleDesc());
	EXPECT_FALSE(a == b);
	EXPECT_NE(device->buffer(a), device->buffer(b));
}

TEST_F(D3D12Buffer, DestroyKeepsTheBufferUntilTheGpuIsDone)
{
	// No frame has run: the GPU has not reached the next signal yet.
	const BufferHandle handle = device->createBuffer(triangleDesc());
	ASSERT_FALSE(handle.isNull());
	device->destroy(handle);
	EXPECT_NE(device->buffer(handle), nullptr);
}

TEST_F(D3D12Buffer, WaitIdleReleasesDestroyedBuffers)
{
	const BufferHandle handle = device->createBuffer(triangleDesc());
	ASSERT_FALSE(handle.isNull());
	device->destroy(handle);
	device->waitIdle();
	EXPECT_EQ(device->buffer(handle), nullptr);
}

TEST_F(D3D12Buffer, FramesReleaseDestroyedBuffers)
{
	// Destroyed during frame 0: the frame's end signals the value noted by destroy. Once the
	// device has come back to that slot, the GPU has passed it.
	const BufferHandle handle = device->createBuffer(triangleDesc());
	ASSERT_FALSE(handle.isNull());

	device->beginFrame();
	device->destroy(handle);
	device->endFrame();
	EXPECT_NE(device->buffer(handle), nullptr);

	for (std::uint32_t frame = 0; frame < lattice::rhi::kFramesInFlight; ++frame) {
		device->beginFrame();
		device->endFrame();
	}
	device->beginFrame();
	EXPECT_EQ(device->buffer(handle), nullptr);
	device->endFrame();
}

TEST_F(D3D12Buffer, DestroyBetweenFramesWaitsForTheNextSignal)
{
	// After endFrame, before beginFrame: the next signal is the next frame's end.
	const BufferHandle handle = device->createBuffer(triangleDesc());
	ASSERT_FALSE(handle.isNull());

	device->beginFrame();
	device->endFrame();
	device->destroy(handle);
	device->waitIdle();
	EXPECT_EQ(device->buffer(handle), nullptr);
}

TEST_F(D3D12Buffer, OnlyReachedBuffersAreReleased)
{
	const BufferHandle early = device->createBuffer(triangleDesc());
	const BufferHandle late = device->createBuffer(triangleDesc());

	device->beginFrame();
	device->destroy(early);
	device->endFrame();

	device->beginFrame();
	device->destroy(late);		// noted for the end of this frame, not signalled yet
	device->endFrame();

	// Back on frame 0's slot: frame 0 is done; frame 1 may not be.
	device->beginFrame();
	EXPECT_EQ(device->buffer(early), nullptr);
	device->endFrame();

	device->waitIdle();
	EXPECT_EQ(device->buffer(late), nullptr);
}

TEST_F(D3D12Buffer, DestroyedSlotsAreReused)
{
	const BufferHandle first = device->createBuffer(triangleDesc());
	device->destroy(first);
	device->waitIdle();
	const BufferHandle second = device->createBuffer(triangleDesc());
	ASSERT_FALSE(second.isNull());
	EXPECT_FALSE(first == second);				// another generation...
	EXPECT_EQ(device->buffer(first), nullptr);	// ...so the old handle stays stale
	EXPECT_NE(device->buffer(second), nullptr);
}

TEST_F(D3D12Buffer, PendingBuffersGoWithTheDevice)
{
	// Destroyed, never waited for: the device releases them when it goes (TearDown).
	device->destroy(device->createBuffer(triangleDesc()));
	device->destroy(device->createBuffer(triangleDesc()));
	SUCCEED();
}

TEST_F(D3D12Buffer, DestroyIgnoresANullHandle)
{
	device->destroy(BufferHandle{});
	EXPECT_TRUE(errors.empty());
}
