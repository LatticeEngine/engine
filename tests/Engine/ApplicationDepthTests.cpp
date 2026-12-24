#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/CommandList.h"
#include "D3D12/Device.h"
#include "Engine/Application.h"
#include "Logging/Logger.h"
#include "Platform/Window.h"
#include "RHI/Buffer.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"
#include "Renderer/Camera.h"
#include "Scene/Component.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

// ADR-0019, step 5: the depth buffer of lattice::engine::Application.
//
// Application does not show it: the tests see what it does. Each frame draws one square over the
// whole window, always at the same depth, and the GPU counts the pixels it writes. A depth buffer
// that is missing, not cleared, or of another size than the window gives another count. Without an
// adapter that runs Direct3D 12, the tests are skipped.

namespace {
	using lattice::Logger;
	using lattice::engine::Application;
	using lattice::engine::ApplicationDesc;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::rhi::Format;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::TextureHandle;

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
	// The whole screen, halfway deep: two clockwise triangles.
	const std::array<Position, 6> kScreen{ {
		{ -1.0f, 1.0f, 0.5f }, { 1.0f, 1.0f, 0.5f }, { 1.0f, -1.0f, 0.5f },
		{ -1.0f, 1.0f, 0.5f }, { 1.0f, -1.0f, 0.5f }, { -1.0f, -1.0f, 0.5f } } };
	const std::array<lattice::rhi::VertexAttribute, 1> kLayout{ { { "POSITION", Format::RGB32Float, 0 } } };

	// Runs a function at each update of the scene: every frame, even the ones that are not drawn.
	class EachFrame : public lattice::scene::Component {
	public:
		std::function<void()> run;
		void update(float /*deltaTime*/) override { run(); }
	};

	constexpr std::uint32_t kMaxFrames = 16;

	// Draws the square each frame, for a given number of updates, and counts its pixels.
	class DepthApp : public Application {
	public:
		DepthApp(const ApplicationDesc& desc, int frames) : Application(desc), _frames(frames) {}

		// One frame drawn: the size of the back buffer and the pixels written.
		struct Drawn {
			int frame;
			std::uint32_t width;
			std::uint32_t height;
			std::uint64_t pixels;
		};
		std::vector<Drawn> drawn;
		std::vector<std::string> debugMessages;		// warnings and errors of the D3D12 debug layer
		bool useDepthFormat = true;					// whether the pipeline takes depthFormat()
		std::function<void(DepthApp&, int)> atFrame;	// runs at each update; frames count from 1

		// Resizes the window as the user would: while pumpEvents() handles the messages, at the start
		// of the next frame. Called directly from here, SetWindowPos would add its event before
		// pumpEvents() empties the list.
		void resizeWindow(int width, int height)
		{
			PostMessageW(_resizer, WM_APP, static_cast<WPARAM>(width), static_cast<LPARAM>(height));
		}

		lattice::d3d12::Device& d3d12Device() { return static_cast<lattice::d3d12::Device&>(device()); }

	protected:
		void onStartup() override
		{
			const auto vertexShader = lattice::rhi::loadShader(device().backend(), "Test", ShaderStage::Vertex);
			const auto pixelShader = lattice::rhi::loadShader(device().backend(), "Test", ShaderStage::Pixel);
			ASSERT_TRUE(vertexShader.has_value());
			ASSERT_TRUE(pixelShader.has_value());
			lattice::rhi::PipelineDesc desc;
			desc.vertexShader = &*vertexShader;
			desc.pixelShader = &*pixelShader;
			desc.vertexAttributes = kLayout;
			desc.vertexStride = sizeof(Position);
			desc.renderTargetFormat = swapChain().format();
			if (useDepthFormat)
				desc.depthFormat = depthFormat();
			desc.name = "Test screen";
			_pipeline = device().createPipeline(desc);

			lattice::rhi::BufferDesc bufferDesc;
			bufferDesc.size = sizeof(kScreen);
			bufferDesc.stride = sizeof(Position);
			bufferDesc.initialData = kScreen.data();
			bufferDesc.name = "Test screen";
			_vertices = device().createBuffer(bufferDesc);

			// An invisible window that only receives messages, and resizes the application's one.
			_resizer = CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
			ASSERT_NE(_resizer, nullptr);
			SetWindowLongPtrW(_resizer, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window().nativeHandle().hwnd));
			SetWindowLongPtrW(_resizer, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&DepthApp::resizerProc));

			createQueries();
			if (SUCCEEDED(d3d12Device().nativeDevice().QueryInterface(IID_PPV_ARGS(&_messages))))
				_messages->ClearStoredMessages();

			scene().createNode("each frame").addComponent<EachFrame>().run = [this] {
				++_frame;
				if (atFrame)
					atFrame(*this, _frame);
				if (_frame >= _frames)
					requestQuit();
			};
		}

		void onRender(float /*alpha*/) override
		{
			ASSERT_LT(drawn.size(), kMaxFrames);
			const UINT query = static_cast<UINT>(drawn.size());
			ID3D12GraphicsCommandList& native = static_cast<lattice::d3d12::CommandList&>(commandList()).native();
			native.BeginQuery(_queryHeap.Get(), D3D12_QUERY_TYPE_OCCLUSION, query);
			commandList().setPipeline(_pipeline);
			commandList().setVertexBuffer(_vertices);
			commandList().draw(6);
			native.EndQuery(_queryHeap.Get(), D3D12_QUERY_TYPE_OCCLUSION, query);
			native.ResolveQueryData(_queryHeap.Get(), D3D12_QUERY_TYPE_OCCLUSION, query, 1, _queryResults.Get(), query * sizeof(std::uint64_t));
			drawn.push_back({ _frame, swapChain().width(), swapChain().height(), 0 });
		}

		void onShutdown() override
		{
			DestroyWindow(_resizer);
			device().waitIdle();
			std::uint64_t* mapped = nullptr;
			const D3D12_RANGE all{ 0, kMaxFrames * sizeof(std::uint64_t) };
			ASSERT_TRUE(SUCCEEDED(_queryResults->Map(0, &all, reinterpret_cast<void**>(&mapped))));
			for (std::size_t i = 0; i < drawn.size(); ++i)
				drawn[i].pixels = mapped[i];
			const D3D12_RANGE none{ 0, 0 };
			_queryResults->Unmap(0, &none);

			for (UINT64 i = 0; _messages && i < _messages->GetNumStoredMessages(); ++i) {
				SIZE_T size = 0;
				_messages->GetMessage(i, nullptr, &size);
				std::vector<std::byte> bytes(size);
				auto* message = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
				if (SUCCEEDED(_messages->GetMessage(i, message, &size)) && message->Severity <= D3D12_MESSAGE_SEVERITY_WARNING)
					debugMessages.emplace_back(message->pDescription);
			}
			_messages.Reset();
			_queryHeap.Reset();
			_queryResults.Reset();
		}

	private:
		static LRESULT CALLBACK resizerProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
		{
			if (message != WM_APP)
				return DefWindowProcW(hwnd, message, wParam, lParam);
			const HWND target = reinterpret_cast<HWND>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
			SetWindowPos(target, nullptr, 0, 0, static_cast<int>(wParam), static_cast<int>(lParam), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
			return 0;
		}

		// One query per frame drawn, and the memory the GPU copies their results to.
		void createQueries()
		{
			ID3D12Device& native = d3d12Device().nativeDevice();
			D3D12_QUERY_HEAP_DESC queryDesc{};
			queryDesc.Type = D3D12_QUERY_HEAP_TYPE_OCCLUSION;
			queryDesc.Count = kMaxFrames;
			ASSERT_TRUE(SUCCEEDED(native.CreateQueryHeap(&queryDesc, IID_PPV_ARGS(&_queryHeap))));

			D3D12_HEAP_PROPERTIES heap{};
			heap.Type = D3D12_HEAP_TYPE_READBACK;
			D3D12_RESOURCE_DESC desc{};
			desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
			desc.Width = kMaxFrames * sizeof(std::uint64_t);
			desc.Height = 1;
			desc.DepthOrArraySize = 1;
			desc.MipLevels = 1;
			desc.SampleDesc.Count = 1;
			desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
			ASSERT_TRUE(SUCCEEDED(native.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
				D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&_queryResults))));
		}

		int _frames;
		int _frame = 0;
		HWND _resizer = nullptr;
		lattice::rhi::PipelineHandle _pipeline;
		lattice::rhi::BufferHandle _vertices;
		Microsoft::WRL::ComPtr<ID3D12QueryHeap> _queryHeap;
		Microsoft::WRL::ComPtr<ID3D12Resource> _queryResults;
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
	};

	class EngineApplicationDepth : public ::testing::Test {
	protected:
		void SetUp() override
		{
			static const bool hasGpu = lattice::d3d12::Device::create() != nullptr;
			if (!hasGpu)
				GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";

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

		static ApplicationDesc hidden()
		{
			ApplicationDesc desc;
			desc.window.title = "Lattice test";
			desc.window.width = 320;
			desc.window.height = 240;
			desc.window.visible = false;
			return desc;
		}

		// Every frame drawn wrote every pixel of its back buffer.
		static void expectWholeScreens(const DepthApp& app)
		{
			for (const DepthApp::Drawn& frame : app.drawn)
				EXPECT_EQ(frame.pixels, std::uint64_t{ frame.width } * frame.height)
					<< "frame " << frame.frame << ", " << frame.width << "x" << frame.height;
		}

		std::vector<std::string> errors;

	private:
		Level _previousLevel{ Level::Info };
	};
}

TEST_F(EngineApplicationDepth, TheFormatIsKnownBeforeRun)
{
	const DepthApp app(hidden(), 1);
	EXPECT_EQ(app.depthFormat(), Format::D32Float);
	EXPECT_TRUE(errors.empty());
}

TEST_F(EngineApplicationDepth, EachFrameStartsWithAClearedDepthBuffer)
{
	// Not cleared, the square of the first frame would hide the next ones: same depth, not closer.
	DepthApp app(hidden(), 5);
	ASSERT_EQ(app.run(), 0);
	EXPECT_EQ(app.drawn.size(), 5u);
	expectWholeScreens(app);
	EXPECT_TRUE(errors.empty());
	EXPECT_EQ(app.debugMessages, std::vector<std::string>{});
}

TEST_F(EngineApplicationDepth, APipelineWithoutItsFormatIsSkipped)
{
	DepthApp app(hidden(), 1);
	app.useDepthFormat = false;
	ASSERT_EQ(app.run(), 0);
	ASSERT_EQ(app.drawn.size(), 1u);
	EXPECT_EQ(app.drawn[0].pixels, 0u);
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Draw skipped"), std::string::npos);
}

TEST_F(EngineApplicationDepth, FollowsTheSizeOfTheWindow)
{
	DepthApp app(hidden(), 9);
	app.atFrame = [](DepthApp& self, int frame) {
		if (frame == 3)
			self.resizeWindow(900, 700);	// larger
		if (frame == 6)
			self.resizeWindow(400, 300);	// smaller
	};
	ASSERT_EQ(app.run(), 0);
	ASSERT_EQ(app.drawn.size(), 9u);
	EXPECT_EQ(app.drawn[0].width, 320u);
	EXPECT_GT(app.drawn[4].width, 800u);	// the borders are not part of the image
	EXPECT_LT(app.drawn[8].width, 401u);
	expectWholeScreens(app);
	EXPECT_TRUE(errors.empty());
	EXPECT_EQ(app.debugMessages, std::vector<std::string>{});
}

TEST_F(EngineApplicationDepth, OnRenderDrawsOnTopOfTheScene)
{
	// With a camera, the scene is drawn into another image first (ADR-0021, section 9): onRender still
	// gets the back buffer, the depth buffer and the whole window, at every size.
	DepthApp app(hidden(), 9);
	app.atFrame = [](DepthApp& self, int frame) {
		if (frame == 1)
			self.scene().createNode("camera").addComponent<lattice::renderer::Camera>();
		if (frame == 3)
			self.resizeWindow(900, 700);
		if (frame == 6)
			self.resizeWindow(400, 300);
	};
	ASSERT_EQ(app.run(), 0);
	ASSERT_EQ(app.drawn.size(), 9u);
	EXPECT_NE(app.drawn[4].width, app.drawn[0].width);
	EXPECT_FALSE(app.renderer().sceneTexture().isNull());
	expectWholeScreens(app);
	EXPECT_TRUE(errors.empty());
	EXPECT_EQ(app.debugMessages, std::vector<std::string>{});
}

TEST_F(EngineApplicationDepth, HasTheSizeOfTheBackBuffer)
{
	// Counted on the device: a depth target of the size of the window, before and after a resize.
	DepthApp app(hidden(), 3);
	std::vector<std::pair<std::uint32_t, std::uint32_t>> sizes;
	app.atFrame = [&](DepthApp& self, int frame) {
		if (frame == 1)
			self.resizeWindow(900, 700);
		for (std::uint32_t index = 0; index < 32; ++index)
			for (std::uint32_t generation = 1; generation < 8; ++generation)
				if (const auto* texture = self.d3d12Device().texture(TextureHandle{ index, generation }); texture && texture->dsv.ptr != 0) {
					const D3D12_RESOURCE_DESC desc = texture->resource->GetDesc();
					if (frame == 1 || frame == 3)
						sizes.emplace_back(static_cast<std::uint32_t>(desc.Width), desc.Height);
				}
	};
	ASSERT_EQ(app.run(), 0);
	ASSERT_EQ(app.drawn.size(), 3u);
	ASSERT_NE(app.drawn[2].width, app.drawn[0].width);
	ASSERT_FALSE(sizes.empty());
	EXPECT_EQ(sizes.front(), std::make_pair(app.drawn[0].width, app.drawn[0].height));
	EXPECT_NE(std::find(sizes.begin(), sizes.end(), std::make_pair(app.drawn[2].width, app.drawn[2].height)), sizes.end());
}

TEST_F(EngineApplicationDepth, ManyResizesKeepNoOldDepthBuffer)
{
	// More resizes than the device has views, several per frame: dragging a border of the window.
	DepthApp app(hidden(), 6);
	app.atFrame = [](DepthApp& self, int frame) {
		if (frame < 5)
			for (int i = 0; i < 20; ++i)
				self.resizeWindow(400 + 2 * i, 300 + frame);
	};
	ASSERT_EQ(app.run(), 0);
	ASSERT_EQ(app.drawn.size(), 6u);
	EXPECT_NE(app.drawn[5].width, app.drawn[0].width);	// the resizes did reach the application
	expectWholeScreens(app);
	EXPECT_TRUE(errors.empty());
}

TEST_F(EngineApplicationDepth, WithoutADepthBufferNothingIsDrawnUntilAResizeSucceeds)
{
	DepthApp app(hidden(), 8);
	std::vector<TextureHandle> others;
	app.atFrame = [&](DepthApp& self, int frame) {
		if (frame == 2) {
			// Every other view is taken, so the depth buffer of the new size has none.
			lattice::rhi::TextureDesc desc;
			desc.format = Format::D32Float;
			desc.width = 1;
			desc.height = 1;
			for (std::uint32_t i = 0; i + 1 < lattice::d3d12::Device::kMaxDepthTargets; ++i)
				others.push_back(self.device().createTexture(desc));
			self.resizeWindow(500, 400);
		}
		if (frame == 5) {
			for (const TextureHandle other : others)
				self.device().destroy(other);
			self.resizeWindow(600, 450);
		}
	};
	ASSERT_EQ(app.run(), 0);

	// The resize is seen at the frame after: 3, 4 and 5 are not drawn. The loop kept running.
	std::vector<int> frames;
	for (const DepthApp::Drawn& frame : app.drawn)
		frames.push_back(frame.frame);
	EXPECT_EQ(frames, (std::vector<int>{ 1, 2, 6, 7, 8 }));
	expectWholeScreens(app);
	EXPECT_FALSE(errors.empty());
}
