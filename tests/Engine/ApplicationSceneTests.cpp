#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <optional>
#include <thread>

#include "Engine/Application.h"
#include "Math/Vector.h"
#include "RHI/CommandList.h"
#include "RHI/Readback.h"
#include "Renderer/Camera.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"
#include "Scene/Component.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"
#include "Support/DeviceTest.h"

// ADR-0021, steps 6, 7 and 11: lattice::engine::Application draws the scene by itself. The back buffer is read in
// onRender, which runs after the scene. These tests run on each backend.

namespace {
	using lattice::engine::Application;
	using lattice::engine::ApplicationDesc;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::Camera;
	using lattice::renderer::MeshComponent;
	using lattice::renderer::Renderer;
	using lattice::rhi::ResourceState;
	using lattice::scene::Node;
	using lattice::scene::Transform;

	// A camera and a green cube over a red background; the last frame is kept.
	class SceneApp : public Application {
	public:
		SceneApp(const ApplicationDesc& desc, int frames) : Application(desc), _frames(frames) {}

		std::function<void(SceneApp&)> atStartup;	// after the cube and the camera
		std::function<bool(float)> isLastFrame;		// from the given number of frames; the first one by default
		Node* cube = nullptr;
		Node* camera = nullptr;
		std::optional<lattice::rhi::ReadbackData> image;
		std::uint32_t draws = 0;

		// Pixel (x, y): the tone mapping leaves 0.804 of the green, 231.6 once stored in sRGB. Red, green, blue. The image may be stored in another order: only colours with
		// red, green or both are used, never blue.
		[[nodiscard]] bool isGreen(std::uint32_t x, std::uint32_t y) const
		{
			const std::size_t offset = (static_cast<std::size_t>(y) * image->width + x) * 4;
			return std::abs(std::to_integer<int>(image->pixels[offset + 1]) - 232) <= 1 && image->pixels[offset] == std::byte{ 0 } && image->pixels[offset + 2] == std::byte{ 0 };
		}

	protected:
		void onStartup() override
		{
			camera = &scene().createNode("camera");
			camera->addComponent<Transform>(Vec3(0.0f, 0.0f, -2.0f));
			// These two show the colour of the cube as it is.
			Camera& settings = camera->addComponent<Camera>();
			settings.setExposure(-std::log2(1.2f));
			settings.setAntiAliasing(lattice::renderer::AntiAliasing::None);	// each image stands alone
			const Vec3 light(3.14159265f, 3.14159265f, 3.14159265f);
			renderer().setAmbientLight({ light, light });
			const auto green = renderer().createStandardMaterial("Green");
			renderer().material(green)->set("baseColor", Vec4(0.0f, 1.0f, 0.0f, 1.0f));
			cube = &scene().createNode("cube");
			cube->addComponent<MeshComponent>(renderer().createMesh(lattice::renderer::makeCube(), "Cube"), green);
			if (atStartup)
				atStartup(*this);
		}

		void onRender(float alpha) override
		{
			if (++_frame < _frames || (isLastFrame && !isLastFrame(alpha)))
				return;
			draws = renderer().stats().draws;
			const auto backBuffer = swapChain().currentBackBuffer();
			commandList().barrier(backBuffer, ResourceState::RenderTarget, ResourceState::CopySource);
			_readback = commandList().readTexture(backBuffer);
			commandList().barrier(backBuffer, ResourceState::CopySource, ResourceState::RenderTarget);
			requestQuit();
		}

		void onShutdown() override
		{
			device().waitIdle();
			image = device().takeReadback(_readback);
		}

	private:
		int _frames;
		int _frame = 0;
		lattice::rhi::ReadbackHandle _readback;
	};

	class EngineApplicationRendering : public testing::TestWithParam<lattice::rhi::Backend> {
	protected:
		void SetUp() override
		{
			if (!lattice::tests::canRun(GetParam()))
				GTEST_SKIP() << "this machine cannot run the backend";
		}

		static ApplicationDesc hidden()
		{
			ApplicationDesc desc;
			desc.backend = GetParam();
			desc.window.title = "Lattice test";
			desc.window.width = 320;
			desc.window.height = 240;
			desc.window.visible = false;
			desc.clearColor = Vec4(1.0f, 0.0f, 0.0f, 1.0f);
			return desc;
		}
	};
}

TEST_P(EngineApplicationRendering, TheRendererIsASystemOfTheScene)
{
	SceneApp app(hidden(), 1);
	EXPECT_EQ(app.scene().system<Renderer>(), &app.renderer());
}

// For the components that follow the mouse or the keyboard (ADR-0029, section 3).
TEST_P(EngineApplicationRendering, TheInputIsASystemOfTheScene)
{
	SceneApp app(hidden(), 1);
	EXPECT_EQ(app.scene().system<lattice::platform::Input>(), &app.input());
}

TEST_P(EngineApplicationRendering, TheSceneIsDrawnWithoutDrawingCode)
{
	SceneApp app(hidden(), 2);
	ASSERT_EQ(app.run(), 0);
	ASSERT_TRUE(app.image.has_value());
	EXPECT_EQ(app.draws, 1u);
	EXPECT_TRUE(app.isGreen(app.image->width / 2, app.image->height / 2));
	EXPECT_FALSE(app.isGreen(2, 2));	// the background
}

TEST_P(EngineApplicationRendering, WithoutACameraTheBackgroundIsLeft)
{
	SceneApp app(hidden(), 2);
	app.atStartup = [](SceneApp& self) { self.camera->setActive(false); };
	ASSERT_EQ(app.run(), 0);
	ASSERT_TRUE(app.image.has_value());
	EXPECT_EQ(app.draws, 0u);
	EXPECT_FALSE(app.isGreen(app.image->width / 2, app.image->height / 2));
}

// ADR-0029, section 7: what is added to ui() is forgotten at the next frame.
TEST_P(EngineApplicationRendering, TheInterfaceStartsAgainEachFrame)
{
	class Panel : public lattice::scene::Component {
	public:
		lattice::ui::DrawList* list = nullptr;
		int frames = 0;
		void update(float /*deltaTime*/) override
		{
			++frames;
			EXPECT_TRUE(list->vertices().empty()) << "frame " << frames;
			list->addRect({ 0.0f, 0.0f, 10.0f, 10.0f }, Vec4(1.0f, 1.0f, 1.0f, 1.0f));
		}
	};
	SceneApp app(hidden(), 3);
	const Panel* panel = nullptr;
	app.atStartup = [&](SceneApp& self) {
		Panel& added = self.cube->addComponent<Panel>();
		added.list = &self.ui();
		panel = &added;
	};
	ASSERT_EQ(app.run(), 0);
	EXPECT_EQ(panel->frames, 3);
	ASSERT_EQ(app.ui().commands().size(), 1u);
	const lattice::ui::Rect window{ 0.0f, 0.0f, static_cast<float>(app.swapChain().width()), static_cast<float>(app.swapChain().height()) };
	EXPECT_EQ(app.ui().commands()[0].clip, window);
}

// The font is next to the program, and a text can be written from the start.
TEST_P(EngineApplicationRendering, TheFontOfTheInterfaceIsThere)
{
	SceneApp app(hidden(), 1);
	app.atStartup = [](SceneApp& self) {
		self.ui().begin(lattice::math::Vec2(320.0f, 240.0f));
		EXPECT_GT(self.ui().addText(self.glyphs(), self.font(), "60 FPS", { 0.0f, 0.0f }, 16.0f, Vec4(1.0f, 1.0f, 1.0f, 1.0f)), 30.0f);
	};
	EXPECT_EQ(app.run(), 0);
}

TEST_P(EngineApplicationRendering, AMoveInAFixedStepIsNotLost)
{
	// Brings the cube into view in one fixed step, once: by the end of the frame, the scene no longer
	// lists it among what moved.
	class Bring : public lattice::scene::Component {
	public:
		int steps = 0;
		void fixedUpdate(float /*fixedDeltaTime*/) override
		{
			if (++steps == 1)
				node().transform()->setPosition(Vec3(0.0f, 0.0f, 0.0f));
		}
		void update(float /*deltaTime*/) override { std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
	};
	ApplicationDesc desc = hidden();
	desc.fixedTimeStep = 0.001;
	SceneApp app(desc, 4);
	Bring* bring = nullptr;
	app.atStartup = [&](SceneApp& self) {
		self.cube->transform()->setPosition(Vec3(100.0f, 0.0f, 0.0f));
		bring = &self.cube->addComponent<Bring>();
	};
	ASSERT_EQ(app.run(), 0);
	ASSERT_GE(bring->steps, 2);
	ASSERT_TRUE(app.image.has_value());
	EXPECT_EQ(app.draws, 1u);
	EXPECT_TRUE(app.isGreen(app.image->width / 2, app.image->height / 2));
}

TEST_P(EngineApplicationRendering, AnInterpolatedObjectIsDrawnAtTheTimeOfTheFrame)
{
	// Goes from side to side, 0.4 metre per step.
	class Shake : public lattice::scene::Component {
	public:
		void fixedUpdate(float /*fixedDeltaTime*/) override
		{
			Transform& transform = *node().transform();
			transform.setPosition(Vec3(transform.position().x > 0.0f ? -0.2f : 0.2f, 0.0f, 0.0f));
			++steps;
		}

		int steps = 0;
	};
	SceneApp app(hidden(), 10);
	float drawnAt = 0.0f;
	float realAt = 0.0f;
	const Shake* shake = nullptr;
	app.atStartup = [&](SceneApp& self) {
		self.cube->transform()->setInterpolated(true);
		shake = &self.cube->addComponent<Shake>();
		self.camera->getComponent<Camera>()->setFieldOfView(1.5707963f);
	};
	// The end of a step looks like the real place: waits for a frame before it. The first step only goes half as far, and a
	// fast machine draws ten frames before the second.
	app.isLastFrame = [&](float alpha) {
		drawnAt = app.cube->transform()->renderMatrix(alpha)[3][0];
		realAt = app.cube->transform()->worldPosition().x;
		return shake->steps >= 2 && alpha > 0.1f && alpha < 0.6f;
	};
	ASSERT_EQ(app.run(), 0);
	ASSERT_TRUE(app.image.has_value());
	ASSERT_GT(std::abs(drawnAt - realAt), 0.15f);

	double sum = 0.0;
	int count = 0;
	const std::uint32_t y = app.image->height / 2;
	for (std::uint32_t x = 0; x < app.image->width; ++x)
		if (app.isGreen(x, y)) {
			sum += x + 0.5;
			++count;
		}
	ASSERT_GT(count, 0);
	// Its front face is 1.5 metre away: with 90 degrees, the image is 3 metres high.
	const double pixelsPerMetre = app.image->height / 3.0;
	const double left = (drawnAt - 0.5) * pixelsPerMetre;
	const double right = (drawnAt + 0.5) * pixelsPerMetre;
	// The side that can be seen, farther, only adds pixels towards the middle of the image.
	const double center = sum / count - app.image->width / 2.0;
	EXPECT_NEAR(center, (left + right) / 2.0, 1.5);
}

LATTICE_TEST_ON_EACH_BACKEND(EngineApplicationRendering);
