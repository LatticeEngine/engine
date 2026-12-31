#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "Asset/SceneConversion.h"
#include "Asset/SceneFile.h"
#include "EditorApp.h"
#include "Logging/LogHistory.h"
#include "Logging/Logger.h"
#include "Logging/Sink/HistorySink.h"
#include "RHI/CommandList.h"
#include "RHI/Readback.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/RegisterComponents.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"
#include "Support/DeviceTest.h"
#include "UI/LogView.h"
#include "Viewport.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// ADR-0029, section 8: the editor opens a scene and shows it in a panel. The window is hidden, the messages of Windows are real.

namespace {
	using lattice::editor::EditorApp;
	using lattice::math::Vec3;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ResourceState;
	using lattice::scene::Node;
	using lattice::scene::Transform;

	// Runs a few frames, and keeps what the viewport shows in the last one. atFrame[n] runs in the frame n, from 1.
	class TestedEditor final : public EditorApp {
	public:
		TestedEditor(lattice::rhi::Backend backend, std::filesystem::path file, std::shared_ptr<lattice::logging::LogHistory> history, int frames)
			: EditorApp(hidden(backend), std::move(file), std::move(history)), _frames(frames) {}

		std::map<int, std::function<void()>> atFrame;
		std::optional<ReadbackData> image;

		void post(UINT message, WPARAM wParam, int x, int y)
		{
			EXPECT_TRUE(PostMessageW(static_cast<HWND>(window().nativeHandle().hwnd), message, wParam, MAKELPARAM(x, y)));
		}

	protected:
		void onRender(float /*alpha*/) override
		{
			++_frame;
			if (const auto found = atFrame.find(_frame); found != atFrame.end())
				found->second();
			if (_frame < _frames)
				return;
			const lattice::rhi::TextureHandle texture = viewport().texture();
			if (!texture.isNull()) {
				commandList().barrier(texture, ResourceState::ShaderRead, ResourceState::CopySource);
				_readback = commandList().readTexture(texture);
				commandList().barrier(texture, ResourceState::CopySource, ResourceState::ShaderRead);
			}
			requestQuit();
		}
		void onShutdown() override
		{
			device().waitIdle();
			if (_readback)
				image = device().takeReadback(*_readback);
		}

	private:
		static lattice::engine::ApplicationDesc hidden(lattice::rhi::Backend backend)
		{
			lattice::engine::ApplicationDesc desc;
			desc.backend = backend;
			desc.window.title = "Lattice test";
			desc.window.width = 900;
			desc.window.height = 600;
			desc.window.visible = false;
			return desc;
		}

		int _frames;
		int _frame = 0;
		std::optional<lattice::rhi::ReadbackHandle> _readback;
	};

	class EditorWindow : public testing::TestWithParam<lattice::rhi::Backend> {
	protected:
		void SetUp() override
		{
			if (!lattice::tests::canRun(GetParam()))
				GTEST_SKIP() << "this machine cannot run the backend";
			lattice::Logger::getInstance().addSink(std::make_unique<lattice::logging::HistorySink>(history));
			folder = std::filesystem::path(testing::TempDir()) / "lattice editor";
			std::filesystem::create_directories(folder);
			writeScene();
		}

		// A large cube in the middle, without a material: the checkerboard gives light by itself or not, so it is under a sky. And a
		// component of a game, that the editor does not know.
		void writeScene()
		{
			lattice::scene::ComponentTypes types;
			lattice::scene::registerComponents(types);
			lattice::renderer::registerComponents(types);
			lattice::scene::Scene scene;
			Node& cube = scene.createNode("cube");
			cube.addComponent<Transform>(Vec3(0.0f, 1.0f, 0.0f)).setScale(Vec3(2.0f, 2.0f, 2.0f));
			cube.addComponent<lattice::renderer::MeshComponent>().setMeshName("Shapes:Cube");
			lattice::asset::SceneData data = lattice::asset::captureScene(scene, types);
			lattice::asset::NodeData& node = data.nodes.at(0);
			node.components.push_back({ "Spin", {} });
			ASSERT_TRUE(lattice::asset::saveSceneFile(file(), data));
		}
		[[nodiscard]] std::filesystem::path file() const { return folder / "Cube.lscene"; }

		[[nodiscard]] static bool consoleSays(EditorApp& app, std::string_view text)
		{
			for (std::size_t i = 0; i < app.console().lines().lineCount(); ++i)
				if (app.console().lines().line(i).find(text) != std::string_view::npos)
					return true;
			return false;
		}

		std::filesystem::path folder;
		std::shared_ptr<lattice::logging::LogHistory> history = std::make_shared<lattice::logging::LogHistory>();
	};

	// Whether two pixels do not have the same colour.
	bool differ(const ReadbackData& image, std::uint32_t x1, std::uint32_t y1, std::uint32_t x2, std::uint32_t y2)
	{
		int difference = 0;
		for (std::size_t channel = 0; channel < 3; ++channel) {
			const std::size_t first = (static_cast<std::size_t>(y1) * image.width + x1) * 4 + channel;
			const std::size_t second = (static_cast<std::size_t>(y2) * image.width + x2) * 4 + channel;
			difference += std::abs(std::to_integer<int>(image.pixels.at(first)) - std::to_integer<int>(image.pixels.at(second)));
		}
		return difference > 12;
	}
}

TEST_P(EditorWindow, OpensASceneAndShowsIt)
{
	TestedEditor app(GetParam(), file(), history, 4);
	app.renderer().setAmbientLight({ Vec3(50.0f, 50.0f, 50.0f), Vec3(50.0f, 50.0f, 50.0f) });
	ASSERT_EQ(app.run(), 0);
	EXPECT_NE(app.scene().root().findChild("cube"), nullptr);
	EXPECT_TRUE(consoleSays(app, "Cube.lscene is open: 1 nodes"));

	// Between the panels, one pixel for one pixel.
	const lattice::ui::Rect& place = app.viewport().rect();
	EXPECT_FLOAT_EQ(place.x, 245.0f);
	EXPECT_FLOAT_EQ(place.width, 900.0f - 245.0f - 305.0f);
	EXPECT_FLOAT_EQ(place.height, 600.0f - 245.0f);
	ASSERT_TRUE(app.image.has_value());
	EXPECT_EQ(app.image->width, 350u);
	EXPECT_EQ(app.image->height, 355u);
	EXPECT_TRUE(differ(*app.image, 175, 200, 5, 5)) << "the cube is not in front of the background";
}

// Without its game, the scene does not lose its components, and nothing moves.
TEST_P(EditorWindow, TheSceneDoesNotRun)
{
	class Counter final : public lattice::scene::Component {
	public:
		int calls = 0;
		void onStart() override { ++calls; }
		void update(float) override { ++calls; }
		void fixedUpdate(float) override { ++calls; }
	};
	TestedEditor app(GetParam(), file(), history, 5);
	Counter* counter = nullptr;
	app.atFrame[1] = [&] { counter = &app.scene().createNode("counter").addComponent<Counter>(); };
	int calls = -1;
	bool isUnknown = false;
	app.atFrame[5] = [&] {
		calls = counter->calls;
		isUnknown = app.scene().root().findChild("cube")->getComponent<lattice::asset::UnknownComponent>() != nullptr;
	};
	ASSERT_EQ(app.run(), 0);
	EXPECT_EQ(calls, 0);
	EXPECT_TRUE(isUnknown);
	EXPECT_FALSE(app.isSceneRunning());
}

TEST_P(EditorWindow, AFileThatIsMissingLeavesTheEditorOpen)
{
	TestedEditor app(GetParam(), folder / "Gone.lscene", history, 3);
	ASSERT_EQ(app.run(), 0);
	EXPECT_EQ(app.scene().nodeCount(), 1u);	// the root
	EXPECT_TRUE(consoleSays(app, "Gone.lscene"));
	EXPECT_TRUE(app.image.has_value());	// the background
}

TEST_P(EditorWindow, TheRightButtonAndTheWheelMoveTheCamera)
{
	TestedEditor app(GetParam(), file(), history, 9);
	const Vec3 position = app.camera().position();
	const Vec3 forward = app.camera().forward();
	app.atFrame[1] = [&] { app.post(WM_MOUSEMOVE, 0, 400, 200); app.post(WM_RBUTTONDOWN, MK_RBUTTON, 400, 200); };
	app.atFrame[3] = [&] { app.post(WM_MOUSEMOVE, MK_RBUTTON, 450, 200); };
	app.atFrame[5] = [&] {
		EXPECT_GT(app.camera().forward().x, forward.x + 0.1f);
		app.post(WM_RBUTTONUP, 0, 450, 200);
		app.post(WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0, 0);
	};
	ASSERT_EQ(app.run(), 0);
	EXPECT_GT(app.camera().position().z, position.z + 0.3f);
}

// The texture follows the panel.
TEST_P(EditorWindow, ABorderThatMovesChangesTheSizeOfTheScene)
{
	TestedEditor app(GetParam(), file(), history, 9);
	app.atFrame[1] = [&] { app.post(WM_MOUSEMOVE, 0, 242, 100); app.post(WM_LBUTTONDOWN, MK_LBUTTON, 242, 100); };
	app.atFrame[3] = [&] { app.post(WM_MOUSEMOVE, MK_LBUTTON, 292, 100); };
	app.atFrame[5] = [&] { app.post(WM_LBUTTONUP, 0, 292, 100); };
	ASSERT_EQ(app.run(), 0);
	ASSERT_TRUE(app.image.has_value());
	EXPECT_EQ(app.image->width, 300u);
	EXPECT_EQ(app.viewport().width(), 300u);
}

LATTICE_TEST_ON_EACH_BACKEND(EditorWindow);
