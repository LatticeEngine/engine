#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
#include "D3D12/Texture.h"
#include "Logging/Logger.h"
#include "Platform/Window.h"
#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/SwapChain.h"
#include "RHI/Texture.h"

// ADR-0019, step 3: createTexture for depth targets, their views and their deferred destruction.
// These tests need a GPU that runs Direct3D 12; on a machine without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::d3d12::Device;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Format;
	using lattice::rhi::TextureDesc;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::TextureUsage;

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

	TextureDesc depthDesc(std::uint32_t width = 64, std::uint32_t height = 32)
	{
		TextureDesc desc;
		desc.usage = TextureUsage::DepthTarget;
		desc.format = Format::D32Float;
		desc.width = width;
		desc.height = height;
		desc.name = "Test depth";
		return desc;
	}

	// A D3D12 device and the Renderer errors of the test.
	class D3D12Texture : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors));

			device = Device::create();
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

		// desc is refused: a null handle, and one error that names the texture.
		void expectRefused(const TextureDesc& desc)
		{
			Logger::getInstance().flush();	// or an identical message would only count as a repeat
			errors.clear();
			EXPECT_TRUE(device->createTexture(desc).isNull());
			ASSERT_EQ(errors.size(), 1u);
			EXPECT_NE(errors[0].find("Test depth"), std::string::npos) << errors[0];
		}

		// As many small depth targets as the device can hold.
		std::vector<TextureHandle> fillTheHeap()
		{
			std::vector<TextureHandle> handles;
			for (std::uint32_t i = 0; i < Device::kMaxDepthTargets; ++i)
				handles.push_back(device->createTexture(depthDesc(1, 1)));
			return handles;
		}

		std::unique_ptr<Device> device;
		std::vector<std::string> errors;

	private:
		Level _previousLevel{ Level::Info };
	};
}

// ---- Creation -----------------------------------------------------------------------------------

TEST_F(D3D12Texture, CreateReturnsATextureOfTheDevice)
{
	const TextureHandle handle = device->createTexture(depthDesc());
	ASSERT_FALSE(handle.isNull());
	const lattice::d3d12::Texture* texture = device->texture(handle);
	ASSERT_NE(texture, nullptr);
	EXPECT_NE(texture->resource, nullptr);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Texture, HasTheSizeAndFormatAskedFor)
{
	const TextureHandle handle = device->createTexture(depthDesc(640, 480));
	ASSERT_FALSE(handle.isNull());
	const D3D12_RESOURCE_DESC desc = device->texture(handle)->resource->GetDesc();
	EXPECT_EQ(desc.Dimension, D3D12_RESOURCE_DIMENSION_TEXTURE2D);
	EXPECT_EQ(desc.Width, 640u);
	EXPECT_EQ(desc.Height, 480u);
	EXPECT_EQ(desc.MipLevels, 1u);
	EXPECT_EQ(desc.Format, DXGI_FORMAT_R32_TYPELESS);	// its views say what it holds
	EXPECT_EQ(device->texture(handle)->format, Format::D32Float);
	EXPECT_NE(desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, 0);
}

TEST_F(D3D12Texture, LivesInVideoMemory)
{
	const TextureHandle handle = device->createTexture(depthDesc());
	ASSERT_FALSE(handle.isNull());
	D3D12_HEAP_PROPERTIES heap{};
	ASSERT_TRUE(SUCCEEDED(device->texture(handle)->resource->GetHeapProperties(&heap, nullptr)));
	EXPECT_EQ(heap.Type, D3D12_HEAP_TYPE_DEFAULT);
}

TEST_F(D3D12Texture, HasADepthViewAndNoRenderTargetView)
{
	const TextureHandle handle = device->createTexture(depthDesc());
	ASSERT_FALSE(handle.isNull());
	EXPECT_NE(device->texture(handle)->dsv.ptr, 0u);
	EXPECT_EQ(device->texture(handle)->rtv.ptr, 0u);
}

TEST_F(D3D12Texture, WithoutANameIsCreatedAnyway)
{
	TextureDesc desc = depthDesc();
	desc.name = {};
	EXPECT_FALSE(device->createTexture(desc).isNull());
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Texture, TheDebugLayerHasNothingToSay)
{
	Microsoft::WRL::ComPtr<ID3D12InfoQueue> messages;
	if (FAILED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&messages))))
		GTEST_SKIP() << "no D3D12 debug layer";
	messages->ClearStoredMessages();

	const TextureHandle handle = device->createTexture(depthDesc());
	ASSERT_FALSE(handle.isNull());
	device->destroy(handle);
	device->waitIdle();

	for (UINT64 i = 0; i < messages->GetNumStoredMessages(); ++i) {
		SIZE_T size = 0;
		messages->GetMessage(i, nullptr, &size);
		std::vector<std::byte> bytes(size);
		auto* message = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
		ASSERT_TRUE(SUCCEEDED(messages->GetMessage(i, message, &size)));
		EXPECT_GT(message->Severity, D3D12_MESSAGE_SEVERITY_WARNING) << message->pDescription;
	}
}

// ---- Invalid descriptions -----------------------------------------------------------------------

TEST_F(D3D12Texture, OfWidthOrHeightZeroIsAnError)
{
	expectRefused(depthDesc(0, 32));
	expectRefused(depthDesc(64, 0));
}

TEST_F(D3D12Texture, TheLargestSizeIsAccepted)
{
	EXPECT_FALSE(device->createTexture(depthDesc(16384, 1)).isNull());
	EXPECT_FALSE(device->createTexture(depthDesc(1, 16384)).isNull());
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Texture, LargerThanTheLargestSizeIsAnError)
{
	expectRefused(depthDesc(16385, 1));
	expectRefused(depthDesc(1, 16385));
	expectRefused(depthDesc(std::numeric_limits<std::uint32_t>::max(), 1));
}

TEST_F(D3D12Texture, OfAnotherFormatIsAnError)
{
	for (const Format format : { Format::Unknown, Format::RGBA8Unorm, Format::RGBA32Float }) {
		TextureDesc desc = depthDesc();
		desc.format = format;
		expectRefused(desc);
	}
}

TEST_F(D3D12Texture, ARefusedDescriptionTakesNoView)
{
	for (std::uint32_t i = 0; i < Device::kMaxDepthTargets; ++i)
		EXPECT_TRUE(device->createTexture(depthDesc(0, 0)).isNull());
	EXPECT_FALSE(device->createTexture(depthDesc()).isNull());
}

// ---- Deferred destruction -----------------------------------------------------------------------

TEST_F(D3D12Texture, DestroyKeepsTheTextureUntilTheGpuIsDone)
{
	const TextureHandle handle = device->createTexture(depthDesc());
	ASSERT_FALSE(handle.isNull());
	device->destroy(handle);
	EXPECT_NE(device->texture(handle), nullptr);
}

TEST_F(D3D12Texture, WaitIdleReleasesDestroyedTextures)
{
	const TextureHandle handle = device->createTexture(depthDesc());
	ASSERT_FALSE(handle.isNull());
	device->destroy(handle);
	device->waitIdle();
	EXPECT_EQ(device->texture(handle), nullptr);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Texture, FramesReleaseDestroyedTextures)
{
	const TextureHandle handle = device->createTexture(depthDesc());
	ASSERT_FALSE(handle.isNull());

	device->beginFrame();
	device->destroy(handle);
	device->endFrame();
	EXPECT_NE(device->texture(handle), nullptr);

	for (std::uint32_t frame = 0; frame < lattice::rhi::kFramesInFlight; ++frame) {
		device->beginFrame();
		device->endFrame();
	}
	EXPECT_EQ(device->texture(handle), nullptr);
}

TEST_F(D3D12Texture, PendingTexturesGoWithTheDevice)
{
	// Destroyed, never waited for: the device releases them when it goes (TearDown).
	device->destroy(device->createTexture(depthDesc()));
	SUCCEED();
}

TEST_F(D3D12Texture, DestroyIgnoresANullHandle)
{
	device->destroy(TextureHandle{});
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Texture, DestroyOfAReleasedTextureIsAnError)
{
	const TextureHandle handle = device->createTexture(depthDesc());
	device->destroy(handle);
	device->waitIdle();
	device->destroy(handle);
	EXPECT_EQ(errors.size(), 1u);
	device->waitIdle();
}

// ---- Views --------------------------------------------------------------------------------------

TEST_F(D3D12Texture, EachTextureHasItsOwnView)
{
	std::set<SIZE_T> views;
	for (const TextureHandle handle : fillTheHeap()) {
		ASSERT_FALSE(handle.isNull());
		views.insert(device->texture(handle)->dsv.ptr);
	}
	EXPECT_EQ(views.size(), Device::kMaxDepthTargets);
	EXPECT_TRUE(errors.empty());
}

TEST_F(D3D12Texture, OneMoreThanTheHeapHoldsIsAnError)
{
	fillTheHeap();
	ASSERT_TRUE(errors.empty());
	expectRefused(depthDesc());
}

TEST_F(D3D12Texture, AViewIsReusedOnlyOnceTheGpuIsDone)
{
	const std::vector<TextureHandle> handles = fillTheHeap();
	const SIZE_T view = device->texture(handles[3])->dsv.ptr;

	device->destroy(handles[3]);
	expectRefused(depthDesc());		// the GPU may still use the view

	device->waitIdle();
	const TextureHandle reused = device->createTexture(depthDesc());
	ASSERT_FALSE(reused.isNull());
	EXPECT_EQ(device->texture(reused)->dsv.ptr, view);
}

TEST_F(D3D12Texture, ManyCreationsInARowNeverRunOutOfViews)
{
	// What resizing a window does: the old depth target goes, a new one comes.
	for (std::uint32_t i = 0; i < 2 * Device::kMaxDepthTargets; ++i) {
		const TextureHandle handle = device->createTexture(depthDesc(1, 1));
		ASSERT_FALSE(handle.isNull()) << "texture " << i;
		device->destroy(handle);
		device->waitIdle();
	}
	EXPECT_TRUE(errors.empty());
}

// ---- The images of the swap chain ---------------------------------------------------------------

TEST_F(D3D12Texture, DestroyRefusesAnImageOfTheSwapChain)
{
	lattice::platform::WindowDesc windowDesc;
	windowDesc.title = "Lattice test";
	windowDesc.width = 320;
	windowDesc.height = 200;
	windowDesc.visible = false;
	const std::unique_ptr<lattice::platform::Window> window = lattice::platform::Window::create(windowDesc);
	ASSERT_NE(window, nullptr);
	const std::unique_ptr<lattice::rhi::SwapChain> swapChain = device->createSwapChain(*window);
	ASSERT_NE(swapChain, nullptr);

	const TextureHandle backBuffer = swapChain->currentBackBuffer();
	device->destroy(backBuffer);
	EXPECT_EQ(errors.size(), 1u);

	device->waitIdle();
	EXPECT_NE(device->texture(backBuffer), nullptr);	// still there: the swap chain keeps working
	swapChain->present();
	device->waitIdle();
}
