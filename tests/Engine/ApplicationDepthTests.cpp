#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "D3D12/Device.h"
#include "Engine/Application.h"
#include "Platform/Window.h"
#include "RHI/Buffer.h"
#include "RHI/Format.h"
#include "RHI/CommandList.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"
#include "Renderer/Camera.h"
#include "Scene/Component.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Support/DeviceTest.h"

// ADR-0019, step 5: the depth buffer of lattice::engine::Application.
//
// Application does not show it: the tests see what it does. Each frame draws one square over the
// whole window, always at the same depth, and the image is read back to count the pixels it wrote. A
// depth buffer that is missing, not cleared, or of another size than the window gives another count.
// The tests run on each backend.

namespace {
	using lattice::engine::Application;
	using lattice::engine::ApplicationDesc;
	using lattice::rhi::Format;
	using lattice::rhi::ResourceState;
	using lattice::rhi::ShaderStage;
	using lattice::rhi::TextureHandle;

	struct Position {
		float x, y, z;
	};
	// The whole screen, halfway deep: two clockwise triangles.
	const std::array<Position, 6> kScreen{ {
		{ -1.0f, 1.0f, 0.5f }, { 1.0f, 1.0f, 0.5f }, { 1.0f, -1.0f, 0.5f },
		{ -1.0f, 1.0f, 0.5f }, { 1.0f, -1.0f, 0.5f }, { -1.0f, -1.0f, 0.5f } } };
	const std::array<lattice::rhi::VertexAttribute, 1> kLayout{ { { 0, Format::RGB32Float, 0 } } };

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
		std::vector<std::string> validationMessages;	// those of the validation layer
		bool useDepthFormat = true;					// whether the pipeline takes depthFormat()
		std::function<void(DepthApp&, int)> atFrame;	// runs at each update; frames count from 1

		// Resizes the window as the user would: while pumpEvents() handles the messages, at the start
		// of the next frame. Called directly from here, SetWindowPos would add its event before
		// pumpEvents() empties the list.
		void resizeWindow(int width, int height)
		{
			PostMessageW(_resizer, WM_APP, static_cast<WPARAM>(width), static_cast<LPARAM>(height));
		}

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

			_messages = lattice::tests::ValidationMessages::watch(device());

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
			// All black, then the draw: what is not black at the end was written by it.
			const TextureHandle backBuffer = swapChain().currentBackBuffer();
			commandList().clearRenderTarget(backBuffer, { 0.0f, 0.0f, 0.0f, 1.0f });
			commandList().setPipeline(_pipeline);
			commandList().setVertexBuffer(_vertices);
			commandList().draw(6);
			commandList().barrier(backBuffer, ResourceState::RenderTarget, ResourceState::CopySource);
			_images.push_back(commandList().readTexture(backBuffer));
			commandList().barrier(backBuffer, ResourceState::CopySource, ResourceState::RenderTarget);
			drawn.push_back({ _frame, swapChain().width(), swapChain().height(), 0 });
		}

		void onShutdown() override
		{
			DestroyWindow(_resizer);
			device().waitIdle();
			for (std::size_t i = 0; i < drawn.size(); ++i) {
				const std::optional<lattice::rhi::ReadbackData> image = device().takeReadback(_images[i]);
				ASSERT_TRUE(image.has_value());
				// The shader draws red and blue: the first byte of a pixel is 255 in every format.
				for (std::size_t byte = 0; byte < image->pixels.size(); byte += 4)
					drawn[i].pixels += image->pixels[byte] == std::byte{ 255 };
			}
			if (_messages != nullptr)
				validationMessages = _messages->take();
			_messages.reset();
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

		int _frames;
		int _frame = 0;
		HWND _resizer = nullptr;
		lattice::rhi::PipelineHandle _pipeline;
		lattice::rhi::BufferHandle _vertices;
		std::vector<lattice::rhi::ReadbackHandle> _images;	// one per frame drawn
		std::unique_ptr<lattice::tests::ValidationMessages> _messages;
	};

	class EngineApplicationDepth : public lattice::tests::LogTest {
	protected:
		void SetUp() override
		{
			LogTest::SetUp();
			if (!lattice::tests::canRun(GetParam()))
				GTEST_SKIP() << "this machine cannot run the backend";
			errors.clear();
		}

		static ApplicationDesc hidden()
		{
			ApplicationDesc desc;
			desc.backend = GetParam();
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
	};
}

TEST_P(EngineApplicationDepth, TheFormatIsKnownBeforeRun)
{
	const DepthApp app(hidden(), 1);
	EXPECT_EQ(app.depthFormat(), Format::D32Float);
	EXPECT_TRUE(errors.empty());
}

TEST_P(EngineApplicationDepth, EachFrameStartsWithAClearedDepthBuffer)
{
	// Not cleared, the square of the first frame would hide the next ones: same depth, not closer.
	DepthApp app(hidden(), 5);
	ASSERT_EQ(app.run(), 0);
	EXPECT_EQ(app.drawn.size(), 5u);
	expectWholeScreens(app);
	EXPECT_TRUE(errors.empty());
	EXPECT_EQ(app.validationMessages, std::vector<std::string>{});
}

TEST_P(EngineApplicationDepth, APipelineWithoutItsFormatIsSkipped)
{
	DepthApp app(hidden(), 1);
	app.useDepthFormat = false;
	ASSERT_EQ(app.run(), 0);
	ASSERT_EQ(app.drawn.size(), 1u);
	EXPECT_EQ(app.drawn[0].pixels, 0u);
	ASSERT_EQ(errors.size(), 1u);
	EXPECT_NE(errors[0].find("Draw skipped"), std::string::npos);
}

TEST_P(EngineApplicationDepth, FollowsTheSizeOfTheWindow)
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
	EXPECT_EQ(app.validationMessages, std::vector<std::string>{});
}

TEST_P(EngineApplicationDepth, OnRenderDrawsOnTopOfTheScene)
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
	EXPECT_EQ(app.validationMessages, std::vector<std::string>{});
}

TEST_P(EngineApplicationDepth, HasTheSizeOfTheBackBuffer)
{
	if (GetParam() != lattice::rhi::Backend::D3D12)
		GTEST_SKIP() << "looks at the textures of the Direct3D 12 device";
	// Counted on the device: a depth target of the size of the window, before and after a resize.
	DepthApp app(hidden(), 3);
	std::vector<std::pair<std::uint32_t, std::uint32_t>> sizes;
	app.atFrame = [&](DepthApp& self, int frame) {
		if (frame == 1)
			self.resizeWindow(900, 700);
		for (std::uint32_t index = 0; index < 32; ++index)
			for (std::uint32_t generation = 1; generation < 8; ++generation)
				if (const auto* texture = static_cast<lattice::d3d12::Device&>(self.device()).texture(TextureHandle{ index, generation }); texture && texture->dsv.ptr != 0) {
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

TEST_P(EngineApplicationDepth, ManyResizesKeepNoOldDepthBuffer)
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

TEST_P(EngineApplicationDepth, WithoutADepthBufferNothingIsDrawnUntilAResizeSucceeds)
{
	if (GetParam() != lattice::rhi::Backend::D3D12)
		GTEST_SKIP() << "fills the heap of depth views of Direct3D 12";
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

LATTICE_TEST_ON_EACH_BACKEND(EngineApplicationDepth);
