#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Logging/Logger.h"
#include "Math/MathsGeneral.h"
#include "Math/Matrix.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "RHI/CommandList.h"
#include "RHI/Format.h"
#include "RHI/Readback.h"
#include "RHI/Texture.h"
#include "Renderer/Camera.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"
#include "Support/DeviceTest.h"

// ADR-0021, steps 6, 7 and 11: the Camera and the MeshComponents of a scene, drawn by the Renderer, then the
// exposure and the tone mapping. The tests of drawing run on each backend.

namespace {
	using lattice::tests::DeviceTest;
	using lattice::Logger;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::Camera;
	using lattice::renderer::MaterialHandle;
	using lattice::renderer::MeshComponent;
	using lattice::renderer::MeshHandle;
	using lattice::renderer::Renderer;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::TextureHandle;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	constexpr float kPi = std::numbers::pi_v<float>;
	const Vec3 kBlack(0.0f, 0.0f, 0.0f);
	const Vec3 kRed(1.0f, 0.0f, 0.0f);
	const Vec3 kGreen(0.0f, 1.0f, 0.0f);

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

	// The curve of LatticeToneMapping.ps.hlsl.
	float toneMapped(float x)
	{
		return std::min((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 1.0f);
	}

	void expectNear(const Vec3& actual, const Vec3& expected, float epsilon = 1e-4f)
	{
		EXPECT_NEAR(actual.x, expected.x, epsilon);
		EXPECT_NEAR(actual.y, expected.y, epsilon);
		EXPECT_NEAR(actual.z, expected.z, epsilon);
	}

	// A camera 2 metres in front of the origin, looking at it, in an image of 16 x 16 pixels. Its field
	// of view is 90 degrees: at a distance d, the image is 2 d metres wide.
	class GpuScene : public DeviceTest {
	protected:
		static constexpr std::uint32_t kSize = 16;

		[[nodiscard]] virtual Format depthFormat() const { return Format::D32Float; }

		void SetUp() override
		{
			DeviceTest::SetUp();
			if (list == nullptr)
				return;
			renderer = std::make_unique<Renderer>(*device, lattice::renderer::RendererDesc{ Format::RGBA16Float, depthFormat() });
			scene = std::make_unique<Scene>();
			scene->addSystem(*renderer);
			// With the exposure of makeCamera, shows the colour of the objects as it is.
			renderer->setAmbientLight({ Vec3(kPi, kPi, kPi), Vec3(kPi, kPi, kPi) });
		}

		void TearDown() override
		{
			scene.reset();	// before the renderer its components use
			renderer.reset();
			DeviceTest::TearDown();
		}

		// One error for each of these, in order, and forgets them.
		void expectErrors(std::initializer_list<std::string_view> expected)
		{
			Logger::getInstance().flush();
			ASSERT_EQ(errors.size(), expected.size());
			std::size_t i = 0;
			for (const std::string_view what : expected) {
				EXPECT_NE(errors[i].find(what), std::string::npos) << errors[i];
				++i;
			}
			errors.clear();
		}

		Camera& makeCamera(const Vec3& position = Vec3(0.0f, 0.0f, -2.0f))
		{
			Node& node = scene->createNode("camera");
			node.addComponent<Transform>(position);
			Camera& camera = node.addComponent<Camera>();
			camera.setFieldOfView(kPi / 2.0f);
			camera.setExposure(-std::log2(1.2f));	// light is multiplied by 1
			camera.setAntiAliasing(lattice::renderer::AntiAliasing::None);	// each image stands alone; see TemporalTests.cpp
			return camera;
		}

		MaterialHandle colored(const Vec3& color)
		{
			const MaterialHandle handle = renderer->createStandardMaterial("Color");
			renderer->material(handle)->set("baseColor", Vec4(color, 1.0f));
			return handle;
		}

		MeshHandle cube()
		{
			if (_cube.isNull())
				_cube = renderer->createMesh(lattice::renderer::makeCube(), "Cube");
			return _cube;
		}

		// A cube with a side of one metre.
		Node& makeCube(const Vec3& position, MaterialHandle material)
		{
			Node& node = scene->createNode("cube");
			node.addComponent<Transform>(position);
			node.addComponent<MeshComponent>(cube(), material);
			return node;
		}

		void update()
		{
			scene->update(0.02f);
			renderer->updateBoxes(*scene);
		}

		// Draws the scene as it is, over background. image is the scene before the tone mapping, with
		// the colours of the materials, and screen what is shown.
		void render(std::uint32_t width = kSize, std::uint32_t height = kSize)
		{
			lattice::rhi::TextureDesc desc;
			desc.usage = lattice::rhi::TextureUsage::RenderTarget;
			desc.format = Format::RGBA16Float;
			desc.width = width;
			desc.height = height;
			desc.clearColor = background;
			const TextureHandle target = device->createTexture(desc);
			TextureHandle depth;
			if (depthFormat() != Format::Unknown) {
				desc.usage = lattice::rhi::TextureUsage::DepthTarget;
				desc.format = depthFormat();
				depth = device->createTexture(desc);
			}

			const auto keep = [this](TextureHandle texture) {
				list->barrier(texture, ResourceState::RenderTarget, ResourceState::CopySource);
				const ReadbackHandle readback = list->readTexture(texture);
				list->barrier(texture, ResourceState::CopySource, ResourceState::RenderTarget);
				return readback;
			};
			const bool hasScene = seenBy != nullptr || renderer->activeCamera() != nullptr;

			device->beginFrame();
			list->begin();
			renderer->render(*list, { target, depth, width, height, background }, alpha, 0.0f, seenBy);
			const ReadbackHandle screenReadback = keep(target);
			const ReadbackHandle sceneReadback = hasScene ? keep(renderer->sceneTexture()) : ReadbackHandle{};
			list->end();
			device->submit(*list);
			device->endFrame();
			device->waitIdle();
			device->destroy(target);
			device->destroy(depth);
			std::optional<ReadbackData> data = device->takeReadback(screenReadback);
			ASSERT_TRUE(data.has_value());
			screen = std::move(*data);
			image = screen;
			if (hasScene) {
				data = device->takeReadback(sceneReadback);
				ASSERT_TRUE(data.has_value());
				image = std::move(*data);
			}
		}

		// The colour of the image at (x, y).
		[[nodiscard]] Vec3 at(std::uint32_t x, std::uint32_t y) const { return pixelAt(image, x, y).xyz(); }
		[[nodiscard]] Vec3 middle() const { return at(image.width / 2, image.height / 2); }

		[[nodiscard]] Vec3 screenAt(std::uint32_t x, std::uint32_t y) const { return pixelAt(screen, x, y).xyz(); }
		[[nodiscard]] Vec3 screenMiddle() const { return screenAt(screen.width / 2, screen.height / 2); }

		// A black cube in the middle that gives out light, in cd/m2.
		void makeLamp(const Vec3& light)
		{
			const MaterialHandle lamp = colored(kBlack);
			renderer->material(lamp)->set("emissive", light);
			makeCube(Vec3(0.0f, 0.0f, 0.0f), lamp);
		}

		float alpha = 1.0f;	// between the last two fixed steps
		Camera* seenBy = nullptr;	// null: the camera of the scene
		Vec4 background{ 0.0f, 0.0f, 0.0f, 1.0f };
		ReadbackData image;
		ReadbackData screen;
		std::unique_ptr<Renderer> renderer;
		std::unique_ptr<Scene> scene;
	private:
		MeshHandle _cube;
	};

	// The caller gives no depth target.
	class GpuSceneWithoutDepth : public GpuScene {
	protected:
		[[nodiscard]] Format depthFormat() const override { return Format::Unknown; }
	};
}

// --- The components, without a Renderer ---

TEST(RendererCamera, Defaults)
{
	Scene scene;
	const Camera& camera = scene.createNode("camera").addComponent<Camera>();
	EXPECT_NEAR(camera.fieldOfView(), kPi / 3.0f, 1e-6f);
	EXPECT_EQ(camera.nearPlane(), 0.1f);
	EXPECT_EQ(camera.farPlane(), 1000.0f);
	EXPECT_EQ(camera.exposure(), 15.0f);
	EXPECT_EQ(camera.priority(), 0);
	EXPECT_EQ(camera.antiAliasing(), lattice::renderer::AntiAliasing::Temporal);
	EXPECT_EQ(camera.renderScale(), 1.0f);
	EXPECT_EQ(camera.sharpness(), 0.3f);
	EXPECT_NE(camera.node().transform(), nullptr);	// added with it
}

TEST(RendererCamera, TheViewIsTheInverseOfItsPlace)
{
	Scene scene;
	Node& parent = scene.createNode("parent");
	parent.addComponent<Transform>(Vec3(1.0f, 2.0f, 3.0f), Quat::fromAxisAngle(Vec3::UNIT_Y, 0.7f));
	Node& node = scene.createNode("camera", parent);
	node.addComponent<Transform>(Vec3(0.0f, 0.0f, 5.0f), Quat::fromAxisAngle(Vec3::UNIT_X, -0.4f));
	const Camera& camera = node.addComponent<Camera>();

	const lattice::math::Mat4 world = node.transform()->worldMatrix();
	expectNear(camera.viewMatrix().transformPoint(world.transformPoint(Vec3(1.0f, -2.0f, 3.0f))), Vec3(1.0f, -2.0f, 3.0f));

	// Scaled, it sees the same thing.
	const Vec3 before = camera.viewMatrix().transformPoint(Vec3(4.0f, 5.0f, 6.0f));
	node.transform()->setScale(Vec3(3.0f, 1.0f, 0.5f));
	expectNear(camera.viewMatrix().transformPoint(Vec3(4.0f, 5.0f, 6.0f)), before);
}

TEST(RendererCamera, TheProjectionFollowsItsSettings)
{
	Scene scene;
	Camera& camera = scene.createNode("camera").addComponent<Camera>();
	camera.setFieldOfView(kPi / 2.0f);
	camera.setClipPlanes(1.0f, 10.0f);
	const lattice::math::Mat4 projection = camera.projectionMatrix(2.0f);
	const Vec4 corner = projection * Vec4(2.0f, 1.0f, 1.0f, 1.0f);	// top right of the near plane
	EXPECT_NEAR(corner.x / corner.w, 1.0f, 1e-5f);
	EXPECT_NEAR(corner.y / corner.w, 1.0f, 1e-5f);
	EXPECT_NEAR(corner.z / corner.w, 1.0f, 1e-5f);	// reversed-Z
	const Vec4 farthest = projection * Vec4(0.0f, 0.0f, 10.0f, 1.0f);
	EXPECT_NEAR(farthest.z / farthest.w, 0.0f, 1e-5f);
}

TEST(RendererCamera, OneMoreEvIsHalfTheLight)
{
	Scene scene;
	Camera& camera = scene.createNode("camera").addComponent<Camera>();
	EXPECT_NEAR(camera.exposureFactor() * 1.2f * 32768.0f, 1.0f, 1e-5f);
	camera.setExposure(0.0f);
	EXPECT_NEAR(camera.exposureFactor(), 1.0f / 1.2f, 1e-6f);
	camera.setExposure(1.0f);
	EXPECT_NEAR(camera.exposureFactor(), 0.5f / 1.2f, 1e-6f);
	camera.setExposure(-1.0f);
	EXPECT_NEAR(camera.exposureFactor(), 2.0f / 1.2f, 1e-6f);
}

TEST(RendererMeshComponent, WithoutARendererItDoesNothing)
{
	Scene scene;
	Node& node = scene.createNode("cube");
	MeshComponent& object = node.addComponent<MeshComponent>(MeshHandle{ 3, 1 }, MaterialHandle{ 4, 1 });
	EXPECT_NE(node.transform(), nullptr);
	object.setMesh(MeshHandle{ 5, 1 });
	object.setMaterial(MaterialHandle{ 6, 1 });
	EXPECT_EQ(object.mesh(), (MeshHandle{ 5, 1 }));
	EXPECT_EQ(object.material(), (MaterialHandle{ 6, 1 }));
	node.setActive(false);
	scene.update(0.02f);
}

// --- What is seen ---

TEST_P(GpuScene, AnObjectIsDrawnWhereItIs)
{
	makeCamera();
	makeCube(Vec3(1.0f, 0.5f, 0.5f), colored(kRed));	// its front face 2 metres away: 4 pixels per metre
	update();
	render();
	expectNear(at(8 + 4, 8 - 2), kRed);		// to the right and up
	expectNear(at(8 - 4, 8 - 2), kBlack);
	expectNear(at(8 + 4, 8 + 4), kBlack);
	EXPECT_EQ(renderer->stats().objects, 1u);
	EXPECT_EQ(renderer->stats().draws, 1u);
}

TEST_P(GpuScene, TheCloserObjectHidesTheOther)
{
	makeCamera();
	makeCube(Vec3(0.0f, 0.0f, 0.0f), colored(kRed));
	makeCube(Vec3(0.0f, 0.0f, 3.0f), colored(kGreen));
	update();
	render();
	expectNear(middle(), kRed);
	EXPECT_EQ(renderer->stats().draws, 2u);
}

TEST_P(GpuScene, TheImageFollowsTheProportionsOfTheTarget)
{
	makeCamera();
	makeCube(Vec3(0.0f, 0.0f, 0.5f), colored(kRed));
	update();
	render(32, 16);
	// As high as wide: 4 pixels each way, though the image is twice as wide.
	expectNear(at(16 + 1, 8), kRed);
	expectNear(at(16 + 3, 8), kBlack);
	expectNear(at(16, 8 + 1), kRed);
	expectNear(at(16, 8 + 3), kBlack);
}

TEST_P(GpuScene, NormalsStayPerpendicularWhenStretched)
{
	makeCamera();
	// The surface shows the normal. A face turned by 45 degrees, then stretched by its parent: turned
	// like a position, its normal would lean the other way.
	const MeshHandle plane = renderer->createMesh(lattice::renderer::makePlane(4.0f, 4.0f), "Plane");
	Node& parent = scene->createNode("stretched");
	parent.addComponent<Transform>(Vec3(0.0f, 0.0f, 0.0f), Quat::IDENTITY, Vec3(1.0f, 3.0f, 1.0f));
	Node& node = scene->createNode("plane", parent);
	node.addComponent<Transform>(Vec3(0.0f, 0.0f, 0.0f), Quat::fromAxisAngle(Vec3::UNIT_X, -kPi / 4.0f));
	node.addComponent<MeshComponent>(plane, renderer->createMaterial({ .surface = "Normals" }));
	update();
	render();
	// Up and towards the camera, (0, 1, -1), then divided by the scale: (0, 1/3, -1).
	expectNear(at(4, 8), Vec3(0.0f, 1.0f, -3.0f) / std::sqrt(10.0f), 0.01f);
}

// --- Culling ---

TEST_P(GpuScene, WhatIsOutOfViewIsNotDrawn)
{
	makeCamera();
	const MaterialHandle red = colored(kRed);
	makeCube(Vec3(0.0f, 0.0f, 0.0f), red);
	makeCube(Vec3(0.0f, 0.0f, -10.0f), red);	// behind
	makeCube(Vec3(50.0f, 0.0f, 0.0f), red);
	makeCube(Vec3(0.0f, 0.0f, 2000.0f), red);	// past the far plane
	update();
	render();
	EXPECT_EQ(renderer->stats().objects, 4u);
	EXPECT_EQ(renderer->stats().draws, 1u);
}

TEST_P(GpuScene, AMovedObjectIsFollowed)
{
	makeCamera();
	Node& parent = scene->createNode("parent");
	parent.addComponent<Transform>(Vec3(100.0f, 0.0f, 0.0f));
	Node& node = scene->createNode("cube", parent);
	node.addComponent<MeshComponent>(cube(), colored(kRed));
	update();
	render();
	EXPECT_EQ(renderer->stats().draws, 0u);

	parent.transform()->setPosition(Vec3(0.0f, 0.0f, 0.0f));	// it moves with its parent
	update();
	render();
	EXPECT_EQ(renderer->stats().draws, 1u);
	expectNear(middle(), kRed);

	node.transform()->setPosition(Vec3(0.0f, 100.0f, 0.0f));
	update();
	render();
	EXPECT_EQ(renderer->stats().draws, 0u);
}

TEST_P(GpuScene, ATurnedCameraSeesSomethingElse)
{
	Camera& camera = makeCamera(Vec3(0.0f, 0.0f, 0.0f));
	makeCube(Vec3(3.0f, 0.0f, 0.0f), colored(kRed));
	makeCube(Vec3(0.0f, 0.0f, 3.0f), colored(kGreen));
	update();
	render();
	expectNear(middle(), kGreen);
	camera.node().transform()->setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, kPi / 2.0f));	// from +Z to +X
	update();
	render();
	expectNear(middle(), kRed);
	EXPECT_EQ(renderer->stats().draws, 1u);
}

// --- Enabled, disabled, destroyed ---

TEST_P(GpuScene, ADisabledObjectIsNotDrawn)
{
	makeCamera();
	Node& parent = scene->createNode("parent");
	Node& node = makeCube(Vec3(0.0f, 0.0f, 0.0f), colored(kRed));
	node.setParent(parent);
	update();

	parent.setActive(false);
	render();
	EXPECT_EQ(renderer->stats().objects, 0u);
	expectNear(middle(), kBlack);

	// Moved while disabled: found at its new place.
	node.transform()->setPosition(Vec3(50.0f, 0.0f, 0.0f));
	update();
	parent.setActive(true);
	render();
	EXPECT_EQ(renderer->stats().objects, 1u);
	EXPECT_EQ(renderer->stats().draws, 0u);
}

TEST_P(GpuScene, ADestroyedObjectIsNotDrawn)
{
	makeCamera();
	const MaterialHandle red = colored(kRed);
	Node& first = makeCube(Vec3(0.0f, 0.0f, 0.0f), red);
	Node& second = makeCube(Vec3(1.0f, 0.0f, 0.0f), red);
	Node& third = makeCube(Vec3(-1.0f, 0.0f, 0.0f), red);
	update();
	scene->destroy(first);
	second.removeComponent(*second.getComponent<MeshComponent>());
	third.transform()->setPosition(Vec3(-1.0f, 0.5f, 0.0f));	// the others still move
	update();
	render();
	EXPECT_EQ(renderer->stats().objects, 1u);
	EXPECT_EQ(renderer->stats().draws, 1u);
	expectNear(middle(), kBlack);
}

TEST_P(GpuScene, ANodeCanShowSeveralMeshes)
{
	makeCamera();
	Node& node = makeCube(Vec3(0.0f, 0.0f, 0.0f), colored(kRed));
	MeshComponent& second = node.addComponent<MeshComponent>(cube(), colored(kGreen));
	update();
	render();
	EXPECT_EQ(renderer->stats().draws, 2u);
	node.removeComponent(second);
	node.transform()->setPosition(Vec3(0.0f, 0.0f, 1.0f));
	update();
	render();
	EXPECT_EQ(renderer->stats().draws, 1u);
	expectNear(middle(), kRed);
}

// --- Its mesh and its material ---

TEST_P(GpuScene, AnotherMeshOrMaterial)
{
	makeCamera();
	MeshComponent& object = *makeCube(Vec3(0.0f, 0.0f, 0.0f), colored(kRed)).getComponent<MeshComponent>();
	update();
	object.setMaterial(colored(kGreen));
	render();
	expectNear(middle(), kGreen);
	expectNear(at(1, 1), kBlack);
	object.setMesh(renderer->createMesh(lattice::renderer::makeCube(2.9f), "Large"));	// its box too, without a move
	render();
	expectNear(at(1, 1), kGreen);
	object.setMesh({});
	render();
	EXPECT_EQ(renderer->stats().draws, 0u);
	object.setMesh(cube());
	object.setMaterial({});
	render();
	EXPECT_EQ(renderer->stats().draws, 1u);	// the checkerboard; null is not an error
}

TEST_P(GpuScene, AnObjectWithoutAMaterialIsACheckerboard)
{
	makeCamera();
	makeCube(Vec3(0.0f, 0.0f, 0.0f), {});
	update();
	// The face of the cube is at 1.5 m, where the image is 3 m wide: 64 pixels, and 8 for each square.
	render(192, 192);
	EXPECT_EQ(renderer->stats().draws, 1u);

	const Vec3 magenta(1.0f, 0.0f, 1.0f);
	const bool firstIsMagenta = at(68, 68).x > 0.5f;
	for (std::uint32_t row = 0; row < 8; ++row)
		for (std::uint32_t column = 0; column < 8; ++column) {
			SCOPED_TRACE("square " + std::to_string(column) + ", " + std::to_string(row));
			const bool isMagenta = ((row + column) % 2 == 0) == firstIsMagenta;
			// Near two opposite corners: the squares have sharp edges.
			expectNear(at(64 + column * 8 + 1, 64 + row * 8 + 1), isMagenta ? magenta : kBlack);
			expectNear(at(64 + column * 8 + 6, 64 + row * 8 + 6), isMagenta ? magenta : kBlack);
		}
}

TEST_P(GpuScene, TheCheckerboardIsOneMaterialForAll)
{
	makeCamera(Vec3(0.0f, 0.0f, -10.0f));
	const MaterialHandle red = colored(kRed);
	for (int i = 0; i < 4; ++i)
		makeCube(Vec3(static_cast<float>(i), 0.0f, 0.0f), i == 3 ? red : MaterialHandle{});
	update();
	for (int frame = 0; frame < 2; ++frame) {
		render();
		EXPECT_EQ(renderer->stats().draws, 4u);
		EXPECT_EQ(renderer->stats().pipelineChanges, 1u);
		EXPECT_EQ(renderer->stats().materialChanges, 2u);
	}
}

TEST_P(GpuScene, ADestroyedMeshOrMaterialIsLoggedOnce)
{
	makeCamera();
	const MaterialHandle red = colored(kRed);
	const MeshHandle other = renderer->createMesh(lattice::renderer::makeCube(), "Other");
	Node& node = makeCube(Vec3(0.0f, 0.0f, 0.0f), red);
	MeshComponent& object = *node.getComponent<MeshComponent>();
	object.setMesh(other);
	update();
	renderer->destroy(other);
	for (int i = 0; i < 3; ++i) {
		node.transform()->setPosition(Vec3(0.0f, 0.0f, 0.1f * static_cast<float>(i)));
		update();
		render();
		EXPECT_EQ(renderer->stats().draws, 0u);
	}
	expectErrors({ "The node \"cube\" is not drawn: its mesh no longer exists" });

	object.setMesh(cube());
	render();
	EXPECT_EQ(renderer->stats().draws, 1u);
	renderer->destroy(red);
	render();
	render();
	EXPECT_EQ(renderer->stats().draws, 1u);
	expectErrors({ "The node \"cube\" is drawn with a checkerboard: its material no longer exists" });
	object.setMaterial(colored(kGreen));
	render();
	expectNear(middle(), kGreen);
}

// --- Cameras ---

TEST_P(GpuScene, WithoutACameraNothingIsDrawn)
{
	makeCube(Vec3(0.0f, 0.0f, 0.0f), colored(kRed));
	update();
	render();
	EXPECT_EQ(renderer->activeCamera(), nullptr);
	EXPECT_EQ(renderer->stats().objects, 1u);
	EXPECT_EQ(renderer->stats().draws, 0u);
	expectNear(middle(), kBlack);
}

TEST_P(GpuScene, TheCameraWithTheHighestPriorityIsUsed)
{
	Camera& first = makeCamera();
	Camera& second = makeCamera();
	EXPECT_EQ(renderer->activeCamera(), &first);	// among equals, the first
	second.setPriority(1);
	EXPECT_EQ(renderer->activeCamera(), &second);
	second.node().setActive(false);
	EXPECT_EQ(renderer->activeCamera(), &first);
	second.node().setActive(true);
	EXPECT_EQ(renderer->activeCamera(), &second);
	scene->destroy(second.node());
	update();
	EXPECT_EQ(renderer->activeCamera(), &first);
	first.setPriority(-5);
	EXPECT_EQ(renderer->activeCamera(), &first);
}

// --- Order ---

TEST_P(GpuScene, ObjectsAreGroupedBySurfaceThenByMaterial)
{
	makeCamera(Vec3(0.0f, 0.0f, -10.0f));
	const MaterialHandle red = colored(kRed);
	const MaterialHandle green = colored(kGreen);
	const MaterialHandle normals = renderer->createMaterial({ .surface = "Normals" });
	for (int i = 0; i < 4; ++i) {
		const float x = static_cast<float>(i);
		makeCube(Vec3(x, 0.0f, 0.0f), red);
		makeCube(Vec3(x, 1.0f, 0.0f), normals);
		makeCube(Vec3(x, 2.0f, 0.0f), green);
	}
	update();
	render();
	EXPECT_EQ(renderer->stats().draws, 12u);
	EXPECT_EQ(renderer->stats().pipelineChanges, 2u);
	EXPECT_EQ(renderer->stats().materialChanges, 3u);
}

TEST_P(GpuScene, FromNearToFar)
{
	makeCamera();
	// Three squares at the same place, whose vertices have another normal: at the same depth, the last one
	// drawn stays. A triangle far behind, too thin to be seen, moves the centre of their boxes away.
	const MaterialHandle normals = renderer->createMaterial({ .surface = "Normals" });
	const auto square = [&](float behind) {
		lattice::renderer::MeshData data;
		const Vec3 normal = Vec3(behind, 0.0f, -1.0f).normalisedCopy();
		for (const auto& [x, y] : { std::pair{ -1.0f, 1.0f }, std::pair{ 1.0f, 1.0f }, std::pair{ 1.0f, -1.0f }, std::pair{ -1.0f, -1.0f } })
			data.vertices.push_back({ Vec3(x, y, 0.0f), normal, {} });
		data.vertices.push_back({ Vec3(0.0f, 0.0f, behind), normal, {} });
		data.indices = { 0, 1, 2, 0, 2, 3, 4, 4, 4 };
		return renderer->createMesh(data);
	};
	for (const float behind : { 4.0f, 1.0f, 2.0f })
		scene->createNode("square").addComponent<MeshComponent>(square(behind), normals);
	update();
	render();
	EXPECT_EQ(renderer->stats().draws, 3u);
	EXPECT_NEAR(middle().x / -middle().z, 4.0f, 0.05f);	// the farthest
}

// --- The depth, for what is drawn on top (ADR-0023) ---

TEST_P(GpuSceneWithoutDepth, TheCloserObjectStillHidesTheOther)
{
	makeCamera();
	makeCube(Vec3(0.0f, 0.0f, 3.0f), colored(kGreen));
	makeCube(Vec3(0.0f, 0.0f, 0.0f), colored(kRed));
	makeCube(Vec3(0.0f, 0.0f, 1.5f), colored(kGreen));
	update();
	render();
	expectNear(middle(), kRed);
}

// --- HDR, exposure, tone mapping ---

TEST_P(GpuScene, ColorsAboveOneAreKept)
{
	makeCamera().setExposure(0.0f);
	makeLamp(Vec3(1.2f, 12.0f, 6000.0f));
	update();
	render();
	const Vec3 color = middle();
	EXPECT_NEAR(color.x, 1.0f, 0.001f);
	EXPECT_NEAR(color.y, 10.0f, 0.01f);
	EXPECT_NEAR(color.z, 5000.0f, 5.0f);
	// On screen, still in order, and never above 1.
	expectNear(screenMiddle(), Vec3(toneMapped(1.0f), toneMapped(10.0f), 1.0f), 0.002f);
	EXPECT_NEAR(screenMiddle().x, 0.8f, 0.005f);
	EXPECT_EQ(pixelAt(screen, 8, 8).w, 1.0f);
}

TEST_P(GpuScene, OneMoreEvMakesTheSceneHalfAsBright)
{
	Camera& camera = makeCamera();
	makeLamp(Vec3(20000.0f, 10000.0f, 0.0f));
	camera.setExposure(14.0f);
	update();
	render();
	const Vec3 before = middle();
	EXPECT_NEAR(before.x, 20000.0f / (1.2f * 16384.0f), 0.002f);
	camera.setExposure(15.0f);
	render();
	expectNear(middle(), before * 0.5f, 0.001f);
	expectNear(screenMiddle(), Vec3(toneMapped(before.x * 0.5f), toneMapped(before.y * 0.5f), 0.0f), 0.002f);
}

TEST_P(GpuScene, AnExtremeColorIsWhiteAndNotBlack)
{
	Camera& camera = makeCamera();
	camera.setExposure(-10.0f);
	makeLamp(Vec3(1e9f, 1e9f, 1e9f));	// more than a 16-bit float holds
	update();
	render();
	expectNear(screenMiddle(), Vec3(1.0f, 1.0f, 1.0f), 0.001f);
}

TEST_P(GpuScene, TheBackgroundIsToneMappedButNotExposed)
{
	background = Vec4(0.25f, 0.5f, 1.0f, 1.0f);
	Camera& camera = makeCamera();
	for (const float exposure : { 0.0f, 15.0f }) {
		camera.setExposure(exposure);
		render();
		expectNear(at(3, 3), Vec3(0.25f, 0.5f, 1.0f), 0.001f);
		expectNear(screenAt(3, 3), Vec3(toneMapped(0.25f), toneMapped(0.5f), toneMapped(1.0f)), 0.002f);
	}
	camera.node().setActive(false);	// nothing draws: shown as it is
	render();
	expectNear(screenAt(3, 3), Vec3(0.25f, 0.5f, 1.0f), 0.001f);
}

TEST_P(GpuScene, TheSceneFollowsTheSizeOfTheTarget)
{
	background = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
	makeCamera();
	makeCube(Vec3(0.0f, 0.0f, 0.0f), colored(kRed));
	update();
	render(16, 16);
	const TextureHandle first = renderer->sceneTexture();
	render(16, 16);
	EXPECT_EQ(renderer->sceneTexture(), first);	// kept
	for (const auto& [width, height] : { std::pair{ 40u, 24u }, std::pair{ 8u, 8u }, std::pair{ 16u, 16u } }) {
		render(width, height);
		EXPECT_EQ(image.width, width);
		EXPECT_EQ(image.height, height);
		expectNear(screenMiddle(), Vec3(toneMapped(1.0f), 0.0f, 0.0f), 0.002f);
		// Every corner is written.
		const Vec3 white(toneMapped(1.0f), toneMapped(1.0f), toneMapped(1.0f));
		expectNear(screenAt(0, 0), white, 0.002f);
		expectNear(screenAt(width - 1, 0), white, 0.002f);
		expectNear(screenAt(0, height - 1), white, 0.002f);
		expectNear(screenAt(width - 1, height - 1), white, 0.002f);
	}
	EXPECT_NE(renderer->sceneTexture(), first);
}

// --- Interpolation ---

TEST_P(GpuScene, AnInterpolatedObjectIsDrawnBetweenItsSteps)
{
	makeCamera();
	Transform& transform = *makeCube(Vec3(-50.0f, 0.0f, 0.0f), colored(kRed)).transform();
	transform.setInterpolated(true);
	const auto step = [&](const Vec3& position) {
		scene->fixedUpdate(0.02f);	// keeps the place it had
		transform.setPosition(position);
		update();
	};
	// Out of view at both steps, but in the middle of the image between them: not culled.
	step(Vec3(50.0f, 0.0f, 0.0f));
	alpha = 0.5f;
	render();
	expectNear(middle(), kRed);
	EXPECT_EQ(renderer->stats().draws, 1u);
	for (const float end : { 0.0f, 1.0f }) {
		alpha = end;
		render();
		expectNear(middle(), kBlack);
	}
	// A teleport back: never seen on the way.
	step(Vec3(-50.0f, 0.0f, 0.0f));
	transform.resetInterpolation();
	alpha = 0.5f;
	render();
	expectNear(middle(), kBlack);
}

TEST_P(GpuScene, TheBoxOfATurningObjectCoversTheMiddle)
{
	// A long bar, at 60 degrees then at -60: it only reaches the image when it is flat, halfway.
	makeCamera(Vec3(0.0f, 0.0f, -2.0f));
	Transform& transform = *makeCube(Vec3(-12.0f, 0.0f, 0.5f), colored(kRed)).transform();
	transform.setInterpolated(true);
	transform.setScale(Vec3(23.0f, 0.5f, 1.0f));
	transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Z, kPi / 3.0f));
	scene->fixedUpdate(0.02f);
	transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Z, -kPi / 3.0f));
	update();
	alpha = 0.5f;
	render();
	EXPECT_EQ(renderer->stats().draws, 1u);
	expectNear(at(4, 8), kRed);
}

TEST_P(GpuScene, AnInterpolatedCameraSeesFromBetweenItsSteps)
{
	Camera& camera = makeCamera(Vec3(0.0f, 0.0f, -2.0f));
	makeCube(Vec3(2.0f, 0.0f, 0.5f), colored(kRed));
	Transform& transform = *camera.node().transform();
	transform.setInterpolated(true);
	scene->fixedUpdate(0.02f);
	transform.setPosition(Vec3(4.0f, 0.0f, -2.0f));
	update();
	alpha = 0.5f;
	render();
	expectNear(middle(), kRed);
	alpha = 0.0f;
	render();
	expectNear(middle(), kBlack);
	alpha = 1.0f;
	render();
	expectNear(middle(), kBlack);
}

// The one of an editor: in another scene, which has no Renderer.
TEST_P(GpuScene, AGivenCameraTakesThePlaceOfTheOneOfTheScene)
{
	makeCube(Vec3(0.0f, 0.0f, 0.0f), colored(kRed));
	makeCube(Vec3(10.0f, 0.0f, 0.0f), colored(kGreen));
	Scene other;
	Node& node = other.createNode("editor camera");
	node.addComponent<Transform>(Vec3(10.0f, 0.0f, -2.0f));
	Camera& given = node.addComponent<Camera>();
	given.setFieldOfView(kPi / 2.0f);
	given.setExposure(-std::log2(1.2f));
	given.setAntiAliasing(lattice::renderer::AntiAliasing::None);
	update();

	seenBy = &given;
	render();	// even if the scene has none
	expectNear(middle(), kGreen);
	makeCamera();
	render();
	expectNear(middle(), kGreen);
	EXPECT_NE(renderer->activeCamera(), &given);
	seenBy = nullptr;
	render();
	expectNear(middle(), kRed);
}

LATTICE_TEST_ON_EACH_BACKEND(GpuScene);
LATTICE_TEST_ON_EACH_BACKEND(GpuSceneWithoutDepth);
