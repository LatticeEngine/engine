#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "Asset/MaterialFile.h"
#include "Asset/SceneConversion.h"
#include "Asset/SceneFile.h"
#include "EditorApp.h"
#include "EditorSettings.h"
#include "FilesPanel.h"
#include "Hierarchy.h"
#include "Inspector.h"
#include "Logging/LogHistory.h"
#include "Logging/Logger.h"
#include "Logging/Sink/HistorySink.h"
#include "MaterialPanel.h"
#include "MaterialPreview.h"
#include "PerformancePanel.h"
#include "Platform/Platform.h"
#include "RHI/CommandList.h"
#include "RHI/Readback.h"
#include "Renderer/Camera.h"
#include "Renderer/Material.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/RegisterComponents.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"
#include "Support/DeviceTest.h"
#include "Tabs.h"
#include "UI/Dialog.h"
#include "UI/LogView.h"
#include "UI/Tree.h"
#include "Viewport.h"
#include "ViewportView.h"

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
		std::string asked;	// the files that it asked for
		std::optional<std::filesystem::path> answer;
		std::filesystem::path settings;	// empty: nothing is kept

		using EditorApp::later;

		void click(float x, float y)
		{
			post(WM_MOUSEMOVE, 0, static_cast<int>(x), static_cast<int>(y));
			post(WM_LBUTTONDOWN, MK_LBUTTON, static_cast<int>(x), static_cast<int>(y));
			post(WM_LBUTTONUP, 0, static_cast<int>(x), static_cast<int>(y));
		}
		void press(WPARAM key)
		{
			const HWND target = static_cast<HWND>(window().nativeHandle().hwnd);
			const UINT scan = MapVirtualKeyW(static_cast<UINT>(key), MAPVK_VK_TO_VSC);
			PostMessageW(target, WM_KEYDOWN, key, static_cast<LPARAM>(scan << 16 | 1));
			PostMessageW(target, WM_KEYUP, key, static_cast<LPARAM>(scan << 16 | 1 | 0xC0000000u));
		}
		void pressWithControl(WPARAM key)
		{
			const HWND target = static_cast<HWND>(window().nativeHandle().hwnd);
			PostMessageW(target, WM_KEYDOWN, VK_CONTROL, 0x001D0001);
			press(key);
			PostMessageW(target, WM_KEYUP, VK_CONTROL, static_cast<LPARAM>(0xC01D0001u));
		}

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
		std::optional<std::filesystem::path> askSceneFile(bool toSave) override
		{
			asked += toSave ? "save " : "open ";
			return answer;
		}
		std::filesystem::path settingsFolder() const override { return settings; }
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
			folder = std::filesystem::path(testing::TempDir()) / (GetParam() == lattice::rhi::Backend::Vulkan ? "lattice editor vulkan" : "lattice editor d3d12") / testing::UnitTest::GetInstance()->current_test_info()->test_suite_name();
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
	EXPECT_TRUE(app.sceneFile() == file());
	EXPECT_NE(app.scene().root().findChild("cube"), nullptr);
	EXPECT_TRUE(consoleSays(app, "Cube.lscene is open: 1 nodes"));

	// Between the panels, one pixel for one pixel.
	const lattice::ui::Rect& place = app.viewport().rect();
	EXPECT_FLOAT_EQ(place.x, 245.0f);
	EXPECT_FLOAT_EQ(place.width, 900.0f - 245.0f - 345.0f);
	EXPECT_LT(place.height, 600.0f - 245.0f);	// the toolbar is above
	ASSERT_TRUE(app.image.has_value());
	EXPECT_EQ(app.image->width, 310u);
	EXPECT_EQ(app.image->height, static_cast<std::uint32_t>(std::lround(place.height)));
	EXPECT_TRUE(differ(*app.image, 155, 180, 5, 5)) << "the cube is not in front of the background";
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
	EXPECT_EQ(app.image->width, 260u);
	EXPECT_EQ(app.viewport().width(), 260u);
}

// Step 11: a node is chosen in the Hierarchy, then hidden, then Ctrl+Z.
TEST_P(EditorWindow, AChangeMadeWithTheMouseIsUndoneWithTheKeyboard)
{
	TestedEditor app(GetParam(), file(), history, 12);
	Node* cube = nullptr;
	const auto click = [&app](const lattice::ui::Rect& place) {
		const int x = static_cast<int>(place.x) + 6;
		const int y = static_cast<int>(place.y + place.height / 2.0f);
		app.post(WM_MOUSEMOVE, 0, x, y);
		app.post(WM_LBUTTONDOWN, MK_LBUTTON, x, y);
		app.post(WM_LBUTTONUP, 0, x, y);
	};
	app.atFrame[2] = [&] {
		cube = app.scene().root().findChild("cube");
		click(app.hierarchy().tree().lineRect(0));
	};
	app.atFrame[4] = [&] {
		EXPECT_EQ(app.editor().selectedNode(), cube);
		ASSERT_NE(app.inspector().row(0, "interpolated"), nullptr);
		click(app.inspector().row(0, "interpolated")->children()[1]->rect());
	};
	app.atFrame[6] = [&] {
		EXPECT_TRUE(cube->transform()->isInterpolated());
		// The place of the key that prints Z on this keyboard.
		const UINT scan = MapVirtualKeyW('Z', MAPVK_VK_TO_VSC);
		PostMessageW(static_cast<HWND>(app.window().nativeHandle().hwnd), WM_KEYDOWN, VK_CONTROL, 0x001D0001);
		PostMessageW(static_cast<HWND>(app.window().nativeHandle().hwnd), WM_KEYDOWN, 'Z', static_cast<LPARAM>(scan << 16 | 1));
	};
	app.atFrame[9] = [&] {
		EXPECT_FALSE(cube->transform()->isInterpolated());
		EXPECT_TRUE(app.editor().canRedo());
	};
	ASSERT_EQ(app.run(), 0);
}

// Step 12: the cube is in the middle of the viewport. A click on it, then on the background.
TEST_P(EditorWindow, AClickInTheViewportSelects)
{
	TestedEditor app(GetParam(), file(), history, 9);
	const auto pixelOf = [&app](const Vec3& point) {
		return *lattice::editor::ViewportView(app.camera().camera(), app.viewport().rect()).toScreen(point);
	};
	app.atFrame[2] = [&] { const auto at = pixelOf(Vec3(0.5f, 1.5f, -1.0f)); app.click(at.x, at.y); };
	app.atFrame[4] = [&] {
		ASSERT_NE(app.editor().selectedNode(), nullptr);
		EXPECT_EQ(app.editor().selectedNode()->name(), "cube");
		const auto at = pixelOf(Vec3(-2.0f, 3.0f, 0.0f));
		app.click(at.x, at.y);
	};
	app.atFrame[6] = [&] { EXPECT_EQ(app.editor().selected(), 0u); };
	ASSERT_EQ(app.run(), 0);
}

TEST_P(EditorWindow, AHandleMovesTheCubeInOneChange)
{
	TestedEditor app(GetParam(), file(), history, 12);
	Node* cube = nullptr;
	lattice::math::Vec2 grip;
	app.atFrame[2] = [&] {
		cube = app.scene().root().findChild("cube");
		app.editor().select(cube->id());
	};
	app.atFrame[4] = [&] {
		grip = *app.viewport().handles().grip(lattice::editor::Handles::Part::X);
		app.post(WM_MOUSEMOVE, 0, static_cast<int>(grip.x), static_cast<int>(grip.y));
		app.post(WM_LBUTTONDOWN, MK_LBUTTON, static_cast<int>(grip.x), static_cast<int>(grip.y));
	};
	app.atFrame[5] = [&] { app.post(WM_MOUSEMOVE, MK_LBUTTON, static_cast<int>(grip.x) + 10, static_cast<int>(grip.y)); };
	app.atFrame[7] = [&] {
		app.post(WM_MOUSEMOVE, MK_LBUTTON, static_cast<int>(grip.x) + 30, static_cast<int>(grip.y));
		app.post(WM_LBUTTONUP, 0, static_cast<int>(grip.x) + 30, static_cast<int>(grip.y));
	};
	app.atFrame[9] = [&] {
		const Vec3 position = cube->transform()->position();
		EXPECT_GT(position.x, 0.2f);
		EXPECT_FLOAT_EQ(position.y, 1.0f);
		app.editor().undo();
		EXPECT_EQ(cube->transform()->position(), Vec3(0.0f, 1.0f, 0.0f));
		EXPECT_FALSE(app.editor().canUndo());
	};
	ASSERT_EQ(app.run(), 0);
}

// The components of the game, that the editor does not know, are still in the file.
TEST_P(EditorWindow, SavesTheSceneSomewhereElse)
{
	const std::filesystem::path other = folder / "Other.lscene";
	std::filesystem::remove(other);
	const auto before = lattice::asset::loadSceneFile(file());
	TestedEditor app(GetParam(), file(), history, 10);
	app.answer = other;
	app.atFrame[2] = [&] {
		app.editor().createNode("new", 0);
		PostMessageW(static_cast<HWND>(app.window().nativeHandle().hwnd), WM_KEYDOWN, VK_SHIFT, 0x002A0001);
		app.pressWithControl('S');
	};
	app.atFrame[5] = [&] {
		EXPECT_EQ(app.asked, "save ");
		EXPECT_EQ(app.sceneFile(), other);
		EXPECT_FALSE(app.editor().isModified());
	};
	ASSERT_EQ(app.run(), 0);
	const auto saved = lattice::asset::loadSceneFile(other);
	ASSERT_TRUE(saved.has_value());
	ASSERT_EQ(saved->nodes.size(), 2u);
	EXPECT_EQ(saved->nodes[0], before->nodes[0]);
	EXPECT_EQ(saved->nodes[1].name, "new");
	EXPECT_EQ(lattice::asset::loadSceneFile(file()), before);	// the first file did not change
}

TEST_P(EditorWindow, AsksBeforeTheChangesAreLost)
{
	TestedEditor app(GetParam(), file(), history, 30);
	app.answer = file();
	bool wasAsked = false;
	app.atFrame[2] = [&] { app.editor().createNode("new", 0); app.pressWithControl('N'); };
	app.atFrame[5] = [&] {
		EXPECT_TRUE(app.dialog().isOpen());
		app.press(VK_ESCAPE);	// no: the scene stays
	};
	app.atFrame[8] = [&] {
		EXPECT_FALSE(app.dialog().isOpen());
		EXPECT_EQ(app.scene().nodeCount(), 3u);
		app.pressWithControl('N');
	};
	app.atFrame[11] = [&] { const lattice::ui::Rect no = app.dialog().buttonRect(1); app.click(no.x + 5.0f, no.y + 5.0f); };
	app.atFrame[14] = [&] {
		EXPECT_EQ(app.scene().nodeCount(), 1u);	// the root
		EXPECT_TRUE(app.sceneFile().empty());
		app.pressWithControl('O');	// nothing to save: no question
	};
	app.atFrame[17] = [&] {
		EXPECT_EQ(app.asked, "open ");
		EXPECT_EQ(app.scene().nodeCount(), 2u);
		app.editor().createNode("new", 0);
		app.post(WM_CLOSE, 0, 0, 0);
	};
	app.atFrame[20] = [&] {
		wasAsked = app.dialog().isOpen();
		app.press(VK_RETURN);	// save, then close
	};
	app.atFrame[29] = [&] { ADD_FAILURE() << "the window did not close"; };
	ASSERT_EQ(app.run(), 0);
	EXPECT_TRUE(wasAsked);
	EXPECT_EQ(lattice::asset::loadSceneFile(file())->nodes.size(), 2u);
}

// ---- Step 14: Play and Stop --------------------------------------------------------------

namespace {
	// A component of a game: moves up, and makes a node at its first update.
	class Climb final : public lattice::scene::Component {
	public:
		void onStart() override { node().scene().createNode("made by the game"); }
		void update(float) override { node().transform()->setPosition(node().transform()->position() + Vec3(0.0f, 0.1f, 0.0f)); }
	};
}

TEST_P(EditorWindow, PlayRunsTheSceneAndStopPutsItBack)
{
	TestedEditor app(GetParam(), file(), history, 26);
	app.settings = folder / "play settings";
	std::uint64_t cube = 0;
	app.atFrame[2] = [&] {
		Node& node = *app.scene().root().findChild("cube");
		cube = node.id();
		node.addComponent<Climb>();	// not known: Stop does not make it again
		app.press(VK_F5);
	};
	app.atFrame[10] = [&] {
		EXPECT_TRUE(app.isPlaying());
		EXPECT_TRUE(std::filesystem::exists(app.settings / "Recovery.lscene"));
		EXPECT_GT(app.scene().findById(cube)->transform()->position().y, 1.2f);
		Node* const made = app.scene().root().findChild("made by the game");
		ASSERT_NE(made, nullptr);
		EXPECT_NE(made->id(), 0u);	// the Hierarchy shows it
		app.editor().rename(cube, "changed");
		EXPECT_TRUE(app.editor().isModified());
		app.press(VK_DELETE);	// for the game: nothing is deleted
		app.press(VK_ESCAPE);
	};
	app.atFrame[14] = [&] {
		EXPECT_FALSE(app.isPlaying());
		EXPECT_FALSE(app.isSceneRunning());
		EXPECT_FALSE(std::filesystem::exists(app.settings / "Recovery.lscene"));
		EXPECT_EQ(app.scene().nodeCount(), 2u);
		Node* const node = app.scene().findById(cube);
		ASSERT_NE(node, nullptr);
		EXPECT_EQ(node->name(), "cube");
		EXPECT_EQ(node->transform()->position(), Vec3(0.0f, 1.0f, 0.0f));
		EXPECT_FALSE(app.editor().isModified());
		app.play();
	};
	// Saving stops first: the file has the scene, not where the game left it.
	app.atFrame[18] = [&] {
		EXPECT_TRUE(app.isPlaying());
		app.scene().findById(cube)->transform()->setPosition(Vec3(9.0f, 9.0f, 9.0f));
		app.later([&] {
			EXPECT_TRUE(app.save());
			EXPECT_FALSE(app.isPlaying());
		});
	};
	ASSERT_EQ(app.run(), 0);
	lattice::scene::Scene saved;
	lattice::scene::ComponentTypes types;
	lattice::scene::registerComponents(types);
	lattice::asset::buildScene(*lattice::asset::loadSceneFile(file()), saved, types);
	ASSERT_NE(saved.findById(cube), nullptr);
	EXPECT_EQ(saved.findById(cube)->transform()->position(), Vec3(0.0f, 1.0f, 0.0f));
}

// The camera of the scene looks away from the cube, and the mouse is for the game.
TEST_P(EditorWindow, PlayUsesTheCameraOfTheScene)
{
	TestedEditor app(GetParam(), file(), history, 12);
	Vec3 forward;
	app.atFrame[2] = [&] {
		Node& node = app.scene().createNode("camera");
		node.addComponent<Transform>(Vec3(0.0f, 50.0f, 0.0f)).setRotation(lattice::math::Quat::fromEuler(-1.0f, 0.0f, 0.0f));	// the sky
		node.addComponent<lattice::renderer::Camera>();
		app.play();
		forward = app.camera().forward();
	};
	app.atFrame[5] = [&] { app.post(WM_MOUSEMOVE, 0, 400, 200); app.post(WM_LBUTTONDOWN, MK_LBUTTON, 400, 200); };
	app.atFrame[7] = [&] {
		EXPECT_TRUE(app.input().isMouseButtonDown(lattice::platform::MouseButton::Left));
		EXPECT_EQ(app.editor().selected(), 0u);
		app.post(WM_LBUTTONUP, 0, 400, 200);
		app.post(WM_RBUTTONDOWN, MK_RBUTTON, 400, 200);
		app.post(WM_MOUSEMOVE, MK_RBUTTON, 450, 200);
		app.post(WM_RBUTTONUP, 0, 450, 200);
	};
	app.atFrame[10] = [&] { EXPECT_EQ(app.camera().forward(), forward); };
	ASSERT_EQ(app.run(), 0);
	ASSERT_TRUE(app.image.has_value());
	EXPECT_FALSE(differ(*app.image, 155, 180, 5, 180)) << "the cube is seen";
}

// The editor stopped during Play: the next one proposes the scene.
TEST_P(EditorWindow, FindsTheSceneOfARunThatStoppedTooEarly)
{
	const std::filesystem::path settings = folder / "recovery settings";
	lattice::asset::SceneData kept = *lattice::asset::loadSceneFile(file());
	kept.nodes[0].name = "not saved";
	lattice::editor::EditorSettings(settings).keepScene(kept, folder / "Lost.lscene");
	TestedEditor app(GetParam(), file(), history, 9);
	app.settings = settings;
	app.atFrame[2] = [&] {
		EXPECT_NE(app.scene().root().findChild("cube"), nullptr);
		ASSERT_TRUE(app.dialog().isOpen());
		app.dialog().answer(0);
	};
	app.atFrame[5] = [&] {
		EXPECT_NE(app.scene().root().findChild("not saved"), nullptr);
		EXPECT_EQ(app.sceneFile(), folder / "Lost.lscene");
		EXPECT_TRUE(app.editor().isModified());
	};
	ASSERT_EQ(app.run(), 0);
	EXPECT_FALSE(lattice::editor::EditorSettings(settings).keptScene().has_value());	// asked once
}

// ---- Step 15: Files, Material, Performance -----------------------------------------------

TEST_P(EditorWindow, AModelIsDraggedFromTheFiles)
{
	TestedEditor app(GetParam(), file(), history, 14);
	app.atFrame[2] = [&] { app.bottomTabs().show(1); };
	app.atFrame[4] = [&] {
		lattice::ui::Tree& tree = app.files().tree();
		std::optional<lattice::ui::Rect> car;
		for (std::size_t line = 0; line < tree.lines().size(); ++line)
			if (tree.items()[tree.lines()[line]].text == "Car.lmotif")
				car = tree.lineRect(line);
		ASSERT_TRUE(car.has_value());
		const int x = static_cast<int>(car->x) + 40;
		const int y = static_cast<int>(car->y) + 8;
		const lattice::ui::Rect& scene = app.viewport().rect();
		app.post(WM_MOUSEMOVE, 0, x, y);
		app.post(WM_LBUTTONDOWN, MK_LBUTTON, x, y);
		app.post(WM_MOUSEMOVE, MK_LBUTTON, x + 30, y - 30);
		app.post(WM_MOUSEMOVE, MK_LBUTTON, static_cast<int>(scene.x) + 40, static_cast<int>(scene.y + scene.height) - 40);
		app.post(WM_LBUTTONUP, 0, static_cast<int>(scene.x) + 40, static_cast<int>(scene.y + scene.height) - 40);
	};
	app.atFrame[9] = [&] {
		ASSERT_NE(app.editor().selectedNode(), nullptr);
		EXPECT_EQ(app.editor().selectedNode()->name(), "Car");
		EXPECT_NEAR(app.editor().selectedNode()->transform()->position().y, 0.0f, 0.01f);	// on the ground
		EXPECT_EQ(app.editor().undoName(), "Add Car");
		app.editor().undo();
		EXPECT_EQ(app.scene().nodeCount(), 2u);
	};
	ASSERT_EQ(app.run(), 0);
}

TEST_P(EditorWindow, AMaterialIsChangedAndWritten)
{
	// Not the same file as the other backend, whose test can run at the same time.
	const std::string name = GetParam() == lattice::rhi::Backend::Vulkan ? "Tested Vulkan.lmaterial" : "Tested D3D12.lmaterial";
	const std::filesystem::path written = lattice::platform::executableDirectory() / "assets" / name;
	lattice::asset::MaterialData data;
	data.values = { { "baseColor", lattice::math::Vec4(1.0f, 0.0f, 0.0f, 1.0f) } };
	ASSERT_TRUE(lattice::asset::saveMaterialFile(written, data));

	const auto roughness = [](const lattice::asset::MaterialData& material) {
		for (const lattice::asset::FieldData& value : material.values)
			if (value.name == "roughness")
				return std::get<float>(value.value);
		return -1.0f;
	};
	const auto withRoughness = [](lattice::asset::MaterialData material, float number) {
		for (lattice::asset::FieldData& value : material.values)
			if (value.name == "roughness")
				value.value = number;
		return material;
	};

	TestedEditor app(GetParam(), file(), history, 16);
	lattice::renderer::MeshComponent* cube = nullptr;
	app.atFrame[2] = [&] {
		cube = app.scene().root().findChild("cube")->getComponent<lattice::renderer::MeshComponent>();
		cube->setMaterialName(name);
		app.material().open(name);
		app.rightTabs().show(1);
		EXPECT_EQ(app.material().name(), name);
		EXPECT_FLOAT_EQ(roughness(app.material().data()), 0.5f);	// not in the file, but the surface has it
	};
	app.atFrame[5] = [&] {
		EXPECT_FALSE(app.material().preview().texture().isNull());
		const lattice::renderer::MaterialHandle before = cube->material();
		app.material().change(withRoughness(app.material().data(), 0.6f), false);	// the mouse moves
		EXPECT_EQ(lattice::asset::loadMaterialFile(written), data);
		app.material().change(withRoughness(app.material().data(), 0.7f), true);
		EXPECT_EQ(cube->material(), before);	// the same one, with another value
		EXPECT_FLOAT_EQ(roughness(*lattice::asset::loadMaterialFile(written)), 0.7f);
		EXPECT_FALSE(app.editor().isModified());
		app.editor().undo();
		EXPECT_FLOAT_EQ(roughness(app.material().data()), 0.5f);
		EXPECT_FLOAT_EQ(roughness(*lattice::asset::loadMaterialFile(written)), 0.5f);
		EXPECT_FALSE(app.editor().canUndo());

		// This one cannot change: the object receives a new material.
		lattice::asset::MaterialData both = app.material().data();
		both.twoSided = true;
		app.material().change(both);
		const lattice::renderer::Material* const made = app.renderer().material(cube->material());
		ASSERT_NE(made, nullptr);
		EXPECT_TRUE(made->isTwoSided());
		EXPECT_EQ(cube->materialName(), name);
	};
	ASSERT_EQ(app.run(), 0);
	std::filesystem::remove(written);
}

TEST_P(EditorWindow, ThePerformanceIsMeasured)
{
	TestedEditor app(GetParam(), file(), history, 60);
	app.atFrame[2] = [&] { app.bottomTabs().show(2); };
	ASSERT_EQ(app.run(), 0);
	EXPECT_GT(app.performance().average(), 0.0f);
	EXPECT_GE(app.performance().longest(), app.performance().average());
}

LATTICE_TEST_ON_EACH_BACKEND(EditorWindow);
