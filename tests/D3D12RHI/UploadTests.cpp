#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
#include "D3D12/Uploader.h"
#include "Logging/Logger.h"
#include "Math/Vector.h"
#include "Platform/Window.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/SwapChain.h"
#include "ReadBuffer.h"

// ADR-0020, step 3: grouped copies, and buffers in video memory.
//
//   createBuffer(desc)             records a copy, sent before the next work of the GPU
//   submit, endFrame, waitIdle     send the copies that wait
//
// These tests need a GPU that runs Direct3D 12; on a machine without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::d3d12::Uploader;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::BufferDesc;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::Format;
	using lattice::rhi::PipelineHandle;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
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

	struct Position {
		float x, y, z;
	};
	// Two clockwise triangles over the whole screen.
	const std::array<Position, 6> kScreen{ {
		{ -1.0f, 1.0f, 0.5f }, { 1.0f, 1.0f, 0.5f }, { 1.0f, -1.0f, 0.5f },
		{ -1.0f, 1.0f, 0.5f }, { 1.0f, -1.0f, 0.5f }, { -1.0f, -1.0f, 0.5f },
	} };
	const std::array<lattice::rhi::VertexAttribute, 1> kLayout{ { { "POSITION", Format::RGB32Float, 0 } } };

	// Bytes that differ from one place to the next, and from one seed to the next.
	std::vector<std::byte> pattern(std::size_t size, std::uint32_t seed)
	{
		std::vector<std::byte> bytes(size);
		for (std::size_t i = 0; i < size; ++i)
			bytes[i] = static_cast<std::byte>((i * 31 + (i >> 8) * 7 + seed * 101) & 0xFF);
		return bytes;
	}

	BufferDesc bufferDesc(const std::vector<std::byte>& bytes)
	{
		BufferDesc desc;
		desc.size = bytes.size();
		desc.stride = 4;
		desc.initialData = bytes.data();
		desc.name = "Test data";
		return desc;
	}

	class D3D12Upload : public ::testing::Test {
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
			// Missing in Release: the messages are then not checked.
			if (SUCCEEDED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&_messages))))
				_messages->ClearStoredMessages();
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

		// A window, its swap chain, a command list and a pipeline that draws magenta.
		void createScreen()
		{
			lattice::platform::WindowDesc desc;
			desc.title = "Lattice test";
			desc.width = 300;
			desc.height = 200;
			desc.visible = false;
			window = lattice::platform::Window::create(desc);
			ASSERT_NE(window, nullptr);
			swapChain = device->createSwapChain(*window);
			ASSERT_NE(swapChain, nullptr);
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);

			const auto vertexShader = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, "Test", lattice::rhi::ShaderStage::Vertex);
			const auto pixelShader = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, "Test", lattice::rhi::ShaderStage::Pixel);
			ASSERT_TRUE(vertexShader.has_value());
			ASSERT_TRUE(pixelShader.has_value());
			lattice::rhi::PipelineDesc pipelineDesc;
			pipelineDesc.vertexShader = &*vertexShader;
			pipelineDesc.pixelShader = &*pixelShader;
			pipelineDesc.vertexAttributes = kLayout;
			pipelineDesc.vertexStride = sizeof(Position);
			pipelineDesc.renderTargetFormat = swapChain->format();
			pipelineDesc.name = "Test pipeline";
			pipeline = device->createPipeline(pipelineDesc);
			ASSERT_FALSE(pipeline.isNull());
		}

		BufferHandle createScreenVertices()
		{
			BufferDesc desc;
			desc.size = sizeof(kScreen);
			desc.stride = sizeof(Position);
			desc.initialData = kScreen.data();
			desc.name = "Test screen";
			return device->createBuffer(desc);
		}

		// A frame, black then what draw() adds. True if the pixel in the middle ends up magenta.
		template<typename Draw>
		bool drawsMagenta(Draw draw)
		{
			device->beginFrame();
			list->begin();
			const TextureHandle backBuffer = swapChain->currentBackBuffer();
			list->barrier(backBuffer, ResourceState::Present, ResourceState::RenderTarget);
			list->clearRenderTarget(backBuffer, lattice::math::Vec4{ 0.0f, 0.0f, 0.0f, 1.0f });
			list->setRenderTarget(backBuffer);
			list->setViewport({ 0.0f, 0.0f, static_cast<float>(swapChain->width()), static_cast<float>(swapChain->height()) });
			list->setScissor({ 0, 0, swapChain->width(), swapChain->height() });
			list->setPipeline(pipeline);
			draw();
			list->barrier(backBuffer, ResourceState::RenderTarget, ResourceState::CopySource);
			const ReadbackHandle readback = list->readTexture(backBuffer);
			list->barrier(backBuffer, ResourceState::CopySource, ResourceState::Present);
			list->end();
			device->submit(*list);
			swapChain->present();
			device->endFrame();
			device->waitIdle();

			const auto data = device->takeReadback(readback);
			if (!data) {
				ADD_FAILURE() << "no pixels";
				return false;
			}
			const std::size_t middle = (static_cast<std::size_t>(data->height / 2) * data->width + data->width / 2) * 4;
			return data->pixels[middle] == std::byte{ 255 } && data->pixels[middle + 1] == std::byte{ 0 } && data->pixels[middle + 2] == std::byte{ 255 };
		}

		std::vector<std::byte> contents(BufferHandle handle)
		{
			return readBuffer(device->nativeDevice(), *device->buffer(handle)->resource.Get());
		}

		std::vector<std::string> errors;
		std::unique_ptr<lattice::platform::Window> window;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::SwapChain> swapChain;
		std::unique_ptr<lattice::rhi::CommandList> list;
		PipelineHandle pipeline;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel = Level::Info;
	};

	// The class itself, on the D3D12 device of the fixture.
	class D3D12Uploader : public D3D12Upload {
	protected:
		Microsoft::WRL::ComPtr<ID3D12Resource> createTarget(std::uint64_t size)
		{
			D3D12_HEAP_PROPERTIES heap{};
			heap.Type = D3D12_HEAP_TYPE_DEFAULT;
			D3D12_RESOURCE_DESC desc{};
			desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
			desc.Width = size;
			desc.Height = 1;
			desc.DepthOrArraySize = 1;
			desc.MipLevels = 1;
			desc.SampleDesc.Count = 1;
			desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
			Microsoft::WRL::ComPtr<ID3D12Resource> target;
			EXPECT_TRUE(SUCCEEDED(device->nativeDevice().CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&target))));
			return target;
		}
	};
}

TEST_F(D3D12Upload, BuffersAreInVideoMemory)
{
	const std::vector<std::byte> bytes = pattern(1024, 1);
	const BufferHandle handle = device->createBuffer(bufferDesc(bytes));
	ASSERT_FALSE(handle.isNull());
	D3D12_HEAP_PROPERTIES heap{};
	ASSERT_TRUE(SUCCEEDED(device->buffer(handle)->resource->GetHeapProperties(&heap, nullptr)));
	EXPECT_EQ(heap.Type, D3D12_HEAP_TYPE_DEFAULT);
}

TEST_F(D3D12Upload, WaitIdleSendsTheCopies)
{
	const std::vector<std::byte> bytes = pattern(1000, 2);
	const BufferHandle handle = device->createBuffer(bufferDesc(bytes));
	device->waitIdle();
	EXPECT_EQ(contents(handle), bytes);
}

TEST_F(D3D12Upload, EndFrameSendsTheCopies)
{
	const std::vector<std::byte> bytes = pattern(1000, 3);
	device->beginFrame();
	const BufferHandle handle = device->createBuffer(bufferDesc(bytes));
	device->endFrame();		// no submit in this frame
	// Two more frames: beginFrame() has waited for the first one, and waitIdle() was not needed.
	for (std::uint32_t i = 0; i < lattice::rhi::kFramesInFlight; ++i) {
		device->beginFrame();
		device->endFrame();
	}
	EXPECT_EQ(contents(handle), bytes);
}

TEST_F(D3D12Upload, TheDataCanBeReusedRightAfterTheCall)
{
	const std::vector<std::byte> expected = pattern(4096, 4);
	std::vector<std::byte> bytes = expected;
	const BufferHandle handle = device->createBuffer(bufferDesc(bytes));
	std::fill(bytes.begin(), bytes.end(), std::byte{ 0xCD });
	device->waitIdle();
	EXPECT_EQ(contents(handle), expected);
}

// --- A part of a buffer (ADR-0024, section 8) ---

TEST_F(D3D12Upload, WritesAPartOfABuffer)
{
	std::vector<std::byte> bytes = pattern(1000, 6);
	const BufferHandle handle = device->createBuffer(bufferDesc(bytes));
	const std::vector<std::byte> middle = pattern(200, 7);
	const std::vector<std::byte> end = pattern(100, 8);
	EXPECT_TRUE(device->writeBuffer(handle, 300, middle.data(), middle.size()));	// after the first data
	EXPECT_TRUE(device->writeBuffer(handle, 900, end.data(), end.size()));
	EXPECT_TRUE(device->writeBuffer(handle, 1000, nullptr, 0));						// nothing
	device->waitIdle();
	std::copy(middle.begin(), middle.end(), bytes.begin() + 300);
	std::copy(end.begin(), end.end(), bytes.begin() + 900);
	EXPECT_EQ(contents(handle), bytes);

	// Later as well, and in an index buffer.
	EXPECT_TRUE(device->writeBuffer(handle, 0, end.data(), end.size()));
	BufferDesc desc = bufferDesc(bytes);
	desc.usage = lattice::rhi::BufferUsage::Index;
	desc.initialData = nullptr;
	const BufferHandle indices = device->createBuffer(desc);
	EXPECT_TRUE(device->writeBuffer(indices, 0, bytes.data(), bytes.size()));
	device->waitIdle();
	EXPECT_EQ(contents(indices), bytes);
	std::copy(end.begin(), end.end(), bytes.begin());
	EXPECT_EQ(contents(handle), bytes);
}

TEST_F(D3D12Upload, RefusesToWriteOutsideABuffer)
{
	const std::vector<std::byte> bytes = pattern(100, 9);
	const BufferHandle handle = device->createBuffer(bufferDesc(bytes));
	const auto expectRefused = [&](BufferHandle buffer, std::uint64_t offset, std::uint64_t size, std::string_view what) {
		EXPECT_FALSE(device->writeBuffer(buffer, offset, bytes.data(), size));
		Logger::getInstance().flush();
		ASSERT_EQ(errors.size(), 1u);
		EXPECT_NE(errors[0].find(what), std::string::npos) << errors[0];
		errors.clear();
	};
	expectRefused(handle, 1, 100, "Write of 100 bytes at 1");
	expectRefused(handle, 0, 101, "Write of 101 bytes");
	expectRefused(handle, UINT64_MAX - 3, 4, "Write of 4 bytes");	// offset + size is 0
	expectRefused({}, 0, 4, "null or destroyed");
	BufferDesc desc = bufferDesc(bytes);
	desc.usage = lattice::rhi::BufferUsage::Storage;
	expectRefused(device->createBuffer(desc), 0, 4, "updateBuffer");
	device->waitIdle();
	EXPECT_EQ(contents(handle), bytes);
}

TEST_F(D3D12Upload, TheFramesAreCounted)
{
	const std::uint64_t first = device->currentFrame();
	EXPECT_LT(device->completedFrame(), first);
	device->beginFrame();
	device->endFrame();
	EXPECT_EQ(device->currentFrame(), first + 1);
	device->waitIdle();
	EXPECT_GE(device->completedFrame(), first);
	EXPECT_LT(device->completedFrame(), device->currentFrame());
}

TEST_F(D3D12Upload, ManyBuffersKeepTheirOwnData)
{
	std::vector<BufferHandle> handles;
	for (std::uint32_t i = 0; i < 100; ++i)
		handles.push_back(device->createBuffer(bufferDesc(pattern(64 + i * 12, i))));
	device->waitIdle();
	for (std::uint32_t i = 0; i < 100; ++i)
		EXPECT_EQ(contents(handles[i]), pattern(64 + i * 12, i)) << i;
}

TEST_F(D3D12Upload, ALargeBuffer)
{
	const std::vector<std::byte> bytes = pattern(16 * 1024 * 1024, 5);
	const BufferHandle handle = device->createBuffer(bufferDesc(bytes));
	device->waitIdle();
	EXPECT_TRUE(contents(handle) == bytes);	// not EXPECT_EQ: it would print 16 MiB
}

TEST_F(D3D12Upload, ABufferCreatedBeforeTheFrameIsDrawn)
{
	ASSERT_NO_FATAL_FAILURE(createScreen());
	const BufferHandle vertices = createScreenVertices();
	EXPECT_TRUE(drawsMagenta([&] {
		list->setVertexBuffer(vertices);
		list->draw(6);
	}));
	// And again: the buffer stays usable, in its state of a new frame.
	EXPECT_TRUE(drawsMagenta([&] {
		list->setVertexBuffer(vertices);
		list->draw(6);
	}));
}

TEST_F(D3D12Upload, ABufferCreatedDuringAFrameIsDrawnInThatFrame)
{
	ASSERT_NO_FATAL_FAILURE(createScreen());
	EXPECT_FALSE(drawsMagenta([] {}));
	EXPECT_TRUE(drawsMagenta([&] {
		const BufferHandle vertices = createScreenVertices();
		const std::array<std::uint16_t, 6> indices{ 0, 1, 2, 3, 4, 5 };
		BufferDesc desc;
		desc.usage = lattice::rhi::BufferUsage::Index;
		desc.size = sizeof(indices);
		desc.stride = 2;
		desc.initialData = indices.data();
		const BufferHandle indexBuffer = device->createBuffer(desc);
		list->setVertexBuffer(vertices);
		list->setIndexBuffer(indexBuffer);
		list->drawIndexed(6);
		// Destroyed while the frame is still being recorded: they live until it is done.
		device->destroy(vertices);
		device->destroy(indexBuffer);
	}));
}

TEST_F(D3D12Upload, ABufferCanBeDestroyedBeforeItsCopyIsSent)
{
	// TearDown checks the debug layer: it reports a list that uses a released resource.
	device->destroy(device->createBuffer(bufferDesc(pattern(1000, 6))));
	device->waitIdle();

	device->beginFrame();
	device->destroy(device->createBuffer(bufferDesc(pattern(1000, 7))));
	device->endFrame();
	for (std::uint32_t i = 0; i < 3; ++i) {
		device->beginFrame();
		device->endFrame();
	}
}

TEST_F(D3D12Upload, TheDeviceCanGoWithCopiesThatWait)
{
	const BufferHandle handle = device->createBuffer(bufferDesc(pattern(1000, 8)));
	EXPECT_FALSE(handle.isNull());
	// TearDown destroys the device: nothing to do here.
}

TEST_F(D3D12Uploader, HasNothingToSendAtFirst)
{
	Uploader uploader(&device->nativeDevice());
	EXPECT_EQ(uploader.close(), nullptr);
	uploader.retire(1);
	EXPECT_EQ(uploader.retiredCount(), 0u);
	EXPECT_EQ(uploader.allocatorCount(), 0u);
}

TEST_F(D3D12Uploader, GroupsTheCopiesUntilTheyAreSent)
{
	Uploader uploader(&device->nativeDevice());
	const std::uint32_t value = 7;
	const auto a = createTarget(4);
	const auto b = createTarget(4);
	EXPECT_TRUE(uploader.upload(*a.Get(), &value, sizeof(value)));
	EXPECT_TRUE(uploader.upload(*b.Get(), &value, sizeof(value)));
	EXPECT_NE(uploader.close(), nullptr);
	uploader.retire(1);
	EXPECT_EQ(uploader.retiredCount(), 1u);		// one batch for both
	EXPECT_EQ(uploader.close(), nullptr);		// and it is given only once
}

TEST_F(D3D12Uploader, ReusesABatchOnlyAfterItsFenceValue)
{
	Uploader uploader(&device->nativeDevice());
	const std::uint32_t value = 7;
	const auto target = createTarget(4);
	const auto send = [&](std::uint64_t fenceValue) {
		EXPECT_TRUE(uploader.upload(*target.Get(), &value, sizeof(value)));
		EXPECT_NE(uploader.close(), nullptr);
		uploader.retire(fenceValue);
	};
	send(1);
	send(2);
	EXPECT_EQ(uploader.allocatorCount(), 2u);	// the first is still in use
	uploader.releaseCompleted(0);
	EXPECT_EQ(uploader.retiredCount(), 2u);
	uploader.releaseCompleted(1);
	EXPECT_EQ(uploader.retiredCount(), 1u);
	send(3);
	EXPECT_EQ(uploader.allocatorCount(), 2u);	// no new one: the first came back
	uploader.releaseCompleted(3);
	EXPECT_EQ(uploader.retiredCount(), 0u);
}
