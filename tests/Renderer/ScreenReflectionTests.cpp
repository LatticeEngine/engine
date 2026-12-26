#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "Math/Vector.h"
#include "RHI/CommandList.h"
#include "RHI/Readback.h"
#include "RHI/Texture.h"
#include "Renderer/Camera.h"
#include "Renderer/Light.h"
#include "Renderer/Material.h"
#include "Renderer/MeshRenderer.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"
#include "Renderer/Sky.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0025, step 6: boxes that shine by themselves above a mirror. There is no other light: what the mirror shows is
// what it reflects, and black where it finds nothing.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::AntiAliasing;
	using lattice::renderer::Camera;
	using lattice::renderer::MaterialHandle;
	using lattice::renderer::MeshRenderer;
	using lattice::renderer::Renderer;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::TextureUsage;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	constexpr float kFloor = -1.0f;	// the height of the mirror; the camera is at 0
	const Vec3 kRed(4.0f, 1.0f, 0.5f);
	const Vec3 kGreen(0.5f, 3.0f, 1.0f);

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

	float fromHalf(std::uint16_t half)
	{
		const int exponent = (half >> 10) & 0x1F;
		const float mantissa = static_cast<float>(half & 0x3FF);
		const float value = exponent == 0 ? std::ldexp(mantissa, -24) : std::ldexp(mantissa + 1024.0f, exponent - 25);
		return (half & 0x8000) != 0 ? -value : value;
	}

	struct Image {
		std::uint32_t width = 0;
		std::uint32_t height = 0;
		std::vector<Vec3> pixels;
		[[nodiscard]] const Vec3& at(std::uint32_t x, std::uint32_t y) const { return pixels.at(static_cast<std::size_t>(y) * width + x); }
	};

	bool isClose(const Vec3& a, const Vec3& b, float difference)
	{
		return std::abs(a.x - b.x) <= difference && std::abs(a.y - b.y) <= difference && std::abs(a.z - b.z) <= difference;
	}

	class D3D12ScreenReflection : public ::testing::Test {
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
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);

			renderer = std::make_unique<Renderer>(*device, lattice::renderer::RendererDesc{ Format::RGBA16Float, Format::Unknown });
			scene = std::make_unique<Scene>();
			scene->addSystem(*renderer);
			Node& cameraNode = scene->createNode("camera");
			cameraNode.addComponent<Transform>();
			camera = &cameraNode.addComponent<Camera>();
			camera->setFieldOfView(std::numbers::pi_v<float> / 2.0f);
			camera->setExposure(-std::log2(1.2f));	// light is multiplied by 1
			camera->setAntiAliasing(AntiAliasing::None);
		}

		void TearDown() override
		{
			scene.reset();	// before the renderer its components use
			renderer.reset();
			if (device != nullptr) {
				device->waitIdle();
				Logger::getInstance().flush();
				for (const std::string& error : errors)
					ADD_FAILURE() << error;
				for (UINT64 i = 0; _messages && i < _messages->GetNumStoredMessages(); ++i) {
					SIZE_T length = 0;
					_messages->GetMessage(i, nullptr, &length);
					std::vector<std::byte> storage(length);
					auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
					_messages->GetMessage(i, message, &length);
					if (message->Severity <= D3D12_MESSAGE_SEVERITY_WARNING)
						ADD_FAILURE() << message->pDescription;
				}
			}
			_messages.Reset();
			list.reset();
			device.reset();

			Logger& logger = Logger::getInstance();
			logger.clearSinks();
			logger.setMinLevel(_previousLevel);
		}

		Node& makeBox(const Vec3& position, const Vec3& scale, const Vec3& color)
		{
			const MaterialHandle material = renderer->createStandardMaterial("Box");
			renderer->material(material)->set("baseColor", Vec4(0.0f, 0.0f, 0.0f, 1.0f));
			renderer->material(material)->set("roughness", 1.0f);
			renderer->material(material)->set("emissive", color);
			Node& node = scene->createNode("box");
			node.addComponent<Transform>(position).setScale(scale);
			node.addComponent<MeshRenderer>(renderer->createMesh(lattice::renderer::makeCube(), "Box"), material);
			return node;
		}
		Node& makeMirror(float roughness = 0.0f)
		{
			mirrorMaterial = renderer->createStandardMaterial("Mirror");
			renderer->material(mirrorMaterial)->set("metallic", 1.0f);
			renderer->material(mirrorMaterial)->set("roughness", roughness);
			Node& node = scene->createNode("mirror");
			node.addComponent<Transform>(Vec3(0.0f, kFloor, 0.0f));
			node.addComponent<MeshRenderer>(renderer->createMesh(lattice::renderer::makePlane(100.0f, 100.0f), "Mirror"), mirrorMaterial);
			return node;
		}

		// Draws images, and gives the scene of the last one, before the tone mapping.
		Image render(int count, std::uint32_t width = 128, std::uint32_t height = 128)
		{
			lattice::rhi::TextureDesc desc;
			desc.usage = TextureUsage::RenderTarget;
			desc.format = Format::RGBA16Float;
			desc.width = width;
			desc.height = height;
			const TextureHandle target = device->createTexture(desc);
			ReadbackHandle readback;
			for (int i = 0; i < count; ++i) {
				scene->update(0.02f);
				renderer->updateBoxes(*scene);
				device->beginFrame();
				list->begin();
				renderer->render(*list, { target, {}, width, height, Vec4(0.0f, 0.0f, 0.0f, 1.0f) }, 1.0f, 0.02f);
				if (i + 1 == count) {
					const TextureHandle texture = renderer->sceneTexture();
					list->barrier(texture, ResourceState::RenderTarget, ResourceState::CopySource);
					readback = list->readTexture(texture);
					list->barrier(texture, ResourceState::CopySource, ResourceState::RenderTarget);
				}
				list->end();
				device->submit(*list);
				device->endFrame();
			}
			device->waitIdle();
			device->destroy(target);
			const auto data = device->takeReadback(readback);
			Image image;
			if (!data) {
				ADD_FAILURE() << "no data";
				return image;
			}
			image.width = data->width;
			image.height = data->height;
			for (std::size_t i = 0; i + 8 <= data->pixels.size(); i += 8) {
				std::array<std::uint16_t, 4> half{};
				std::memcpy(half.data(), data->pixels.data() + i, 8);
				image.pixels.emplace_back(static_cast<float>(fromHalf(half[0])), static_cast<float>(fromHalf(half[1])), static_cast<float>(fromHalf(half[2])));
			}
			return image;
		}

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
		std::unique_ptr<Renderer> renderer;
		std::unique_ptr<Scene> scene;
		Camera* camera = nullptr;
		MaterialHandle mirrorMaterial;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel = Level::Info;
	};

	// The pixels of found that are not the ones of expected, among those of the lower part where expected has one colour
	// around: the edges are blurred by the size of the previous image, which is halved.
	void expectSameBelow(const Image& found, const Image& expected, std::uint32_t firstRow, float difference)
	{
		ASSERT_EQ(found.pixels.size(), expected.pixels.size());
		std::uint32_t compared = 0;
		std::uint32_t lit = 0;
		std::uint32_t wrong = 0;
		for (std::uint32_t y = firstRow; y + 3 < found.height; ++y)
			for (std::uint32_t x = 3; x + 3 < found.width; ++x) {
				bool isUniform = true;
				for (std::uint32_t j = y - 3; j <= y + 3; ++j)
					for (std::uint32_t i = x - 3; i <= x + 3; ++i)
						isUniform = isUniform && isClose(expected.at(i, j), expected.at(x, y), 0.01f);
				if (!isUniform)
					continue;
				++compared;
				lit += expected.at(x, y).x > 0.0f ? 1 : 0;
				if (!isClose(found.at(x, y), expected.at(x, y), difference) && ++wrong <= 5)
					ADD_FAILURE() << "pixel " << x << ", " << y << ": " << found.at(x, y).x << " " << found.at(x, y).y << " " << found.at(x, y).z
						<< " instead of " << expected.at(x, y).x << " " << expected.at(x, y).y << " " << expected.at(x, y).z;
			}
		EXPECT_EQ(wrong, 0u) << "of " << compared;
		EXPECT_GT(lit, 100u);
	}
}

// The image in a mirror is the one of the same objects upside down, under it.
TEST_F(D3D12ScreenReflection, AMirrorShowsTheObjectsUpsideDown)
{
	makeBox(Vec3(0.0f, -0.75f, 3.0f), Vec3(1.0f, 0.5f, 1.0f), kRed);
	makeBox(Vec3(0.0f, -0.25f, 3.0f), Vec3(1.0f, 0.5f, 1.0f), kGreen);
	Node& mirror = makeMirror();
	for (const std::uint32_t width : { 128u, 201u }) {	// an odd size as well
		SCOPED_TRACE(width);
		mirror.setActive(true);
		const Image found = render(3, width, width - 8);

		mirror.setActive(false);
		Node& red = makeBox(Vec3(0.0f, 2.0f * kFloor + 0.75f, 3.0f), Vec3(1.0f, 0.5f, 1.0f), kRed);
		Node& green = makeBox(Vec3(0.0f, 2.0f * kFloor + 0.25f, 3.0f), Vec3(1.0f, 0.5f, 1.0f), kGreen);
		const Image expected = render(1, width, width - 8);
		red.setActive(false);
		green.setActive(false);
		// The front of the boxes is at 2.5 metres: they touch the mirror 1 / 2.5 under the middle.
		expectSameBelow(found, expected, static_cast<std::uint32_t>((width - 8) * 0.7f) + 3, 0.15f);
	}
}

// Without anti-aliasing the image before is the scene; with it, it is the history, larger than the scene.
TEST_F(D3D12ScreenReflection, WorksWithASceneSmallerThanTheWindow)
{
	makeBox(Vec3(0.0f, -0.5f, 3.0f), Vec3(1.0f), kRed);
	Node& mirror = makeMirror();
	camera->setAntiAliasing(AntiAliasing::Temporal);
	camera->setRenderScale(0.5f);
	const Image found = render(20, 256, 256);
	ASSERT_EQ(found.width, 128u);
	mirror.setActive(false);
	makeBox(Vec3(0.0f, 2.0f * kFloor + 0.5f, 3.0f), Vec3(1.0f), kRed);
	expectSameBelow(found, render(20, 256, 256), 93, 0.25f);
}

// The box hangs very close to the camera, and nothing is under it in the mirror: rays only pass behind it.
TEST_F(D3D12ScreenReflection, NothingComesFromBehindAnObject)
{
	makeBox(Vec3(0.0f, 0.0f, 1.0f), Vec3(0.1f), kRed);
	makeMirror();
	const Image image = render(3);
	EXPECT_GT(image.at(64, 64).x, 3.0f);
	for (std::uint32_t y = 74; y < 128; ++y)
		for (std::uint32_t x = 0; x < 128; ++x)
			ASSERT_LT(image.at(x, y).x, 0.05f) << x << ", " << y;
}

// A wall higher than the image: its reflection stops where the image does.
TEST_F(D3D12ScreenReflection, FadesNearTheEdgesOfTheImage)
{
	makeBox(Vec3(0.0f, 19.0f, 6.0f), Vec3(60.0f, 40.0f, 1.0f), kRed);
	camera->node().transform()->setRotation(Quat::fromEuler(std::numbers::pi_v<float> / 9.0f, 0.0f, 0.0f));	// 20 degrees down
	makeMirror();
	const Image image = render(3, 256, 256);
	bool isFull = false;
	bool isEmpty = false;
	for (std::uint32_t y = 128; y + 1 < 256; ++y) {
		const float here = image.at(128, y).x;
		EXPECT_LT(std::abs(image.at(128, y + 1).x - here), 0.25f * kRed.x) << "row " << y;
		isFull = isFull || here > 0.95f * kRed.x;
		isEmpty = isEmpty || (isFull && here < 0.05f * kRed.x);
	}
	EXPECT_TRUE(isFull);
	EXPECT_TRUE(isEmpty);
}

TEST_F(D3D12ScreenReflection, FadesNearTheLargestRoughness)
{
	makeBox(Vec3(0.0f, -0.25f, 3.0f), Vec3(3.0f, 1.5f, 1.0f), kRed);
	makeMirror();
	const auto seenWith = [this](float roughness) {
		renderer->material(mirrorMaterial)->set("roughness", roughness);
		return render(3).at(64, 96).x;
	};
	float previous = seenWith(0.0f);
	EXPECT_GT(previous, 0.9f * kRed.x);
	for (int i = 1; i <= 25; ++i) {
		const float now = seenWith(0.02f * static_cast<float>(i));
		EXPECT_LT(std::abs(now - previous), 0.25f * kRed.x) << "roughness " << 0.02f * static_cast<float>(i);
		previous = now;
	}
	EXPECT_EQ(previous, 0.0f);

	renderer->setReflectionSettings({ .maxRoughness = 1.0f });
	EXPECT_GT(render(3).at(64, 96).x, 0.2f);
}

// The rougher the mirror, the more the edge of a box is blurred.
TEST_F(D3D12ScreenReflection, ARoughMirrorBlurs)
{
	makeBox(Vec3(-2.0f, -0.25f, 3.0f), Vec3(4.0f, 1.5f, 1.0f), kRed);	// up to the middle
	makeMirror();
	renderer->setReflectionSettings({ .maxRoughness = 1.0f });
	std::uint32_t previous = 0;
	for (const float roughness : { 0.0f, 0.3f, 0.5f }) {
		renderer->material(mirrorMaterial)->set("roughness", roughness);
		const Image image = render(3);
		std::uint32_t mixed = 0;
		for (std::uint32_t x = 32; x < 96; ++x)
			mixed += image.at(x, 100).x > 0.1f * image.at(32, 100).x && image.at(x, 100).x < 0.9f * image.at(32, 100).x ? 1 : 0;
		EXPECT_GT(mixed, previous) << "roughness " << roughness;
		previous = mixed;
	}
}

TEST_F(D3D12ScreenReflection, NeedsAnImageBefore)
{
	makeBox(Vec3(0.0f, -0.25f, 3.0f), Vec3(3.0f, 1.5f, 1.0f), kRed);
	makeMirror();
	const auto seen = [this](std::uint32_t width = 128) { const Image image = render(1, width, 128); return image.at(image.width / 2, 96).x; };
	EXPECT_EQ(seen(), 0.0f);
	EXPECT_GT(seen(), 3.0f);

	camera->resetHistory();
	EXPECT_EQ(seen(), 0.0f);
	EXPECT_GT(seen(), 3.0f);

	EXPECT_EQ(seen(160), 0.0f);
	EXPECT_GT(seen(160), 3.0f);

	renderer->setReflectionSettings({ .screen = false });
	EXPECT_EQ(seen(160), 0.0f);
	EXPECT_EQ(seen(160), 0.0f);
	renderer->setReflectionSettings({});
	EXPECT_EQ(seen(160), 0.0f);
	EXPECT_GT(seen(160), 3.0f);
}

// The image before was made with another exposure.
TEST_F(D3D12ScreenReflection, FollowsTheExposureAtOnce)
{
	makeBox(Vec3(0.0f, -0.25f, 3.0f), Vec3(3.0f, 1.5f, 1.0f), kRed);
	makeMirror();
	const float before = render(3).at(64, 96).x;
	camera->setExposure(-std::log2(1.2f) + 2.0f);	// four times darker
	EXPECT_NEAR(render(1).at(64, 96).x, before / 4.0f, before * 0.01f);
}

// The mirror shows the box where it is now, with the colour found where it was.
TEST_F(D3D12ScreenReflection, FollowsWhatMoves)
{
	Node& box = makeBox(Vec3(-1.0f, -0.25f, 3.0f), Vec3(1.0f, 1.5f, 1.0f), kRed);
	makeMirror();
	render(3);
	box.transform()->setPosition(Vec3(1.0f, -0.25f, 3.0f));
	const Image image = render(1);
	// The front of the box is at 2.5 metres, its middle at 64 + 64 / 2.5 pixels.
	EXPECT_GT(image.at(90, 100).x, 3.0f);
	EXPECT_LT(image.at(38, 100).x, 0.1f);
}

// An object hides the sky in the mirror.
TEST_F(D3D12ScreenReflection, ReplacesTheSky)
{
	scene->createNode("sky").addComponent<lattice::renderer::Sky>();
	Node& sun = scene->createNode("sun");
	sun.addComponent<Transform>().setRotation(Quat::fromEuler(1.0f, 0.5f, 0.0f));
	lattice::renderer::Light& light = sun.addComponent<lattice::renderer::Light>(lattice::renderer::LightType::Directional);
	light.setIntensity(20.0f);
	makeBox(Vec3(0.0f, -0.25f, 3.0f), Vec3(1.0f, 1.5f, 1.0f), Vec3(0.0f));	// it only receives light
	makeMirror();
	const Image first = render(1);	// only the sky is reflected
	const Image image = render(3);
	EXPECT_GT(first.at(64, 96).z, 0.1f);
	EXPECT_LT(image.at(64, 96).z, first.at(64, 96).z * 0.7f);
	EXPECT_TRUE(isClose(image.at(10, 110), first.at(10, 110), first.at(10, 110).z * 0.02f));	// nothing there
}
