#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "RHI/CommandList.h"
#include "RHI/Readback.h"
#include "RHI/Texture.h"
#include "Renderer/Atmosphere.h"
#include "Renderer/AtmosphereImages.h"
#include "Renderer/Camera.h"
#include "Renderer/Light.h"
#include "Renderer/MeshRenderer.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"
#include "Renderer/Sky.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0025, step 3: the Sky component, the background it draws, and the colour it gives to the sun.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::math::toRadians;
	using lattice::renderer::AntiAliasing;
	using lattice::renderer::AtmosphereImages;
	using lattice::renderer::Camera;
	using lattice::renderer::ExposureMode;
	using lattice::renderer::Light;
	using lattice::renderer::LightType;
	using lattice::renderer::MaterialHandle;
	using lattice::renderer::MeshRenderer;
	using lattice::renderer::Renderer;
	using lattice::renderer::Sky;
	using lattice::renderer::sunTransmittance;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::TextureUsage;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	constexpr std::uint32_t kSize = 64;
	constexpr float kPi = std::numbers::pi_v<float>;
	constexpr Vec4 kBackground(1.0f, 0.0f, 1.0f, 1.0f);	// a colour the sky never has

	class CaptureSink : public lattice::logging::Sink {
	public:
		CaptureSink(std::vector<std::string>& errors, std::vector<std::string>& warnings) : _errors(errors), _warnings(warnings) {}
		void write(Level level, Category category, std::string_view msg, std::string_view) override
		{
			if (category == Category::Renderer && level >= Level::Error)
				_errors.emplace_back(msg);
			else if (category == Category::Renderer && level == Level::Warn)
				_warnings.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
		std::vector<std::string>& _warnings;
	};

	float fromHalf(std::uint16_t half)
	{
		const int exponent = (half >> 10) & 0x1F;
		const float mantissa = static_cast<float>(half & 0x3FF) / 1024.0f;
		const float value = exponent == 0 ? std::ldexp(mantissa, -14) : std::ldexp(1.0f + mantissa, exponent - 15);
		return (half & 0x8000) != 0 ? -value : value;
	}

	struct Image {
		std::uint32_t width = 0;
		std::vector<Vec3> pixels;	// z is 0 with two channels
		[[nodiscard]] const Vec3& at(std::uint32_t x, std::uint32_t y) const { return pixels.at(static_cast<std::size_t>(y) * width + x); }
	};

	Image toImage(const ReadbackData& data, std::size_t channels)
	{
		Image image{ data.width, {} };
		for (std::size_t i = 0; i < static_cast<std::size_t>(data.width) * data.height; ++i) {
			std::array<std::uint16_t, 4> half{};
			std::memcpy(half.data(), data.pixels.data() + i * channels * 2, channels * 2);
			image.pixels.emplace_back(fromHalf(half[0]), fromHalf(half[1]), channels > 2 ? fromHalf(half[2]) : 0.0f);
		}
		return image;
	}

	// The axes of the world, turned by a rotation.
	Vec3 forwardOf(const Quat& rotation) { return rotation.toRotationMatrix()[2]; }

	// A camera 2 metres above the ground, with a field of view of 90 degrees, in an image of 64 x 64 pixels. The light is
	// multiplied by 1, and the sun gives 1 lux: the sky is the one of AtmosphereImages.
	class D3D12Sky : public ::testing::Test {
	protected:
		void SetUp() override
		{
			Logger& logger = Logger::getInstance();
			_previousLevel = logger.getMinLevel();
			logger.clearSinks();
			logger.setMinLevel(Level::Debug);
			logger.addSink(std::make_unique<CaptureSink>(errors, warnings));

			device = lattice::d3d12::Device::create();
			if (device == nullptr)
				GTEST_SKIP() << "no GPU running Direct3D 12 on this machine";
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);
			renderer = std::make_unique<Renderer>(*device, lattice::renderer::RendererDesc{ Format::RGBA16Float, Format::D32Float });
			scene = std::make_unique<Scene>();
			scene->addSystem(*renderer);
			// Missing in Release: the messages are then not checked.
			if (SUCCEEDED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&_messages))))
				_messages->ClearStoredMessages();

			Node& cameraNode = scene->createNode("camera");
			cameraNode.addComponent<Transform>(Vec3(0.0f, 2.0f, 0.0f));
			camera = &cameraNode.addComponent<Camera>();
			camera->setFieldOfView(kPi / 2.0f);
			camera->setExposure(-std::log2(1.2f));	// light is multiplied by 1
			camera->setSharpness(0.0f);
			camera->setAntiAliasing(AntiAliasing::None);
			skyNode = &scene->createNode("sky");
			sky = &skyNode->addComponent<Sky>();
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

		// In degrees; height is above the horizon, and around is from +Z to +X.
		static Quat lookingAt(float height, float around) { return Quat::fromEuler(toRadians(-height), toRadians(around), 0.0f); }

		Light& makeSun(float height, float around, float lux = 1.0f)
		{
			sunNode = &scene->createNode("sun");
			sunNode->addComponent<Transform>();
			Light& sun = sunNode->addComponent<Light>(LightType::Directional);
			sun.setIntensity(lux);
			putSun(height, around);
			return sun;
		}
		// Its light goes the other way.
		void putSun(float height, float around) { sunNode->transform()->setRotation(lookingAt(-height, around + 180.0f)); }
		void look(float height, float around) { camera->node().transform()->setRotation(lookingAt(height, around)); }

		Node& makeObject(const lattice::renderer::MeshData& mesh, const Vec3& position, const Vec3& baseColor, const Vec3& emissive = Vec3(0.0f))
		{
			const MaterialHandle material = renderer->createStandardMaterial("Object");
			renderer->material(material)->set("baseColor", Vec4(baseColor.x, baseColor.y, baseColor.z, 1.0f));
			renderer->material(material)->set("emissive", emissive);
			renderer->material(material)->set("roughness", 1.0f);
			Node& node = scene->createNode("object");
			node.addComponent<Transform>(position);
			node.addComponent<MeshRenderer>(renderer->createMesh(mesh, "Object"), material);
			return node;
		}

		// Draws images; the last one is kept: what is shown, the scene and its motion.
		void render(int count = 1, float deltaTime = 0.02f)
		{
			lattice::rhi::TextureDesc desc;
			desc.usage = TextureUsage::RenderTarget;
			desc.format = Format::RGBA16Float;
			desc.width = kSize;
			desc.height = kSize;
			desc.clearColor = kBackground;
			const TextureHandle target = device->createTexture(desc);
			desc = {};
			desc.usage = TextureUsage::DepthTarget;
			desc.format = Format::D32Float;
			desc.width = kSize;
			desc.height = kSize;
			const TextureHandle depth = device->createTexture(desc);
			const auto keep = [this](TextureHandle texture) {
				list->barrier(texture, ResourceState::RenderTarget, ResourceState::CopySource);
				const ReadbackHandle readback = list->readTexture(texture);
				list->barrier(texture, ResourceState::CopySource, ResourceState::RenderTarget);
				return readback;
			};
			std::array<ReadbackHandle, 3> readbacks;
			for (int i = 0; i < count; ++i) {
				scene->update(deltaTime);
				renderer->updateBoxes(*scene);
				device->beginFrame();
				list->begin();
				renderer->render(*list, { target, depth, kSize, kSize, kBackground }, 1.0f, deltaTime);
				if (i + 1 == count)
					readbacks = { keep(target), keep(renderer->sceneTexture()), keep(renderer->motionTexture()) };
				list->end();
				device->submit(*list);
				device->endFrame();
			}
			device->waitIdle();
			device->destroy(target);
			device->destroy(depth);
			const std::optional<ReadbackData> shown = device->takeReadback(readbacks[0]);
			const std::optional<ReadbackData> scenePixels = device->takeReadback(readbacks[1]);
			const std::optional<ReadbackData> moved = device->takeReadback(readbacks[2]);
			ASSERT_TRUE(shown && scenePixels && moved);
			screen = toImage(*shown, 4);
			drawn = toImage(*scenePixels, 4);
			motion = toImage(*moved, 2);
		}

		// Where the centre of a pixel looks.
		static Vec3 directionOf(const Quat& rotation, float x, float y)
		{
			const auto axes = rotation.toRotationMatrix();
			return (axes[2] + axes[0] * ((x + 0.5f) * 2.0f / kSize - 1.0f) + axes[1] * (1.0f - (y + 0.5f) * 2.0f / kSize)).normalisedCopy();
		}
		[[nodiscard]] Quat rotation() const { return camera->node().transform()->rotation(); }

		std::vector<std::string> errors;
		std::vector<std::string> warnings;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
		std::unique_ptr<Renderer> renderer;
		std::unique_ptr<Scene> scene;
		Camera* camera = nullptr;
		Node* skyNode = nullptr;
		Node* sunNode = nullptr;
		Sky* sky = nullptr;
		Image screen;
		Image drawn;
		Image motion;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel = Level::Info;
	};

	void expectClose(const Vec3& found, const Vec3& expected, float part, const std::string& where)
	{
		for (std::size_t c = 0; c < 3; ++c)
			EXPECT_NEAR(found[c], expected[c], std::max(expected[c] * part, 1e-5f)) << where << ", colour " << c;
	}
}

TEST(Sky, HasTheSettingsOfAClearDay)
{
	Scene scene;	// without a Renderer: nothing to know it
	Sky& sky = scene.createNode("sky").addComponent<Sky>();
	EXPECT_EQ(sky.haze(), 1.0f);
	EXPECT_EQ(sky.groundColor(), Vec3(0.3f));
	sky.setHaze(3.0f);
	sky.setGroundColor(Vec3(0.1f, 0.2f, 0.3f));
	EXPECT_EQ(sky.haze(), 3.0f);
	EXPECT_EQ(sky.groundColor(), Vec3(0.1f, 0.2f, 0.3f));
}

// Each pixel is the one of the sky view in its direction, found here with another formula.
TEST_F(D3D12Sky, EachPixelShowsTheSkyInItsDirection)
{
	makeSun(25.0f, 40.0f).setSourceAngle(0.0f);	// no disc
	const float height = 0.002f;
	const Vec3 toSun = forwardOf(lookingAt(25.0f, 40.0f));

	std::unique_ptr<AtmosphereImages> images = AtmosphereImages::create(*device);
	ASSERT_NE(images, nullptr);
	device->beginFrame();
	list->begin();
	images->update(*list, { .sunCosine = toSun.y, .height = height });
	list->barrier(images->view(), ResourceState::ShaderRead, ResourceState::CopySource);
	const ReadbackHandle readback = list->readTexture(images->view());
	list->barrier(images->view(), ResourceState::CopySource, ResourceState::ShaderRead);
	list->end();
	device->submit(*list);
	device->endFrame();
	device->waitIdle();
	const std::optional<ReadbackData> data = device->takeReadback(readback);
	ASSERT_TRUE(data);
	const Image view = toImage(*data, 4);

	const float horizon = std::acos(lattice::renderer::horizonCosine(height));
	struct Look { float height; float around; };
	for (const Look& where : { Look{ 0.0f, 40.0f }, Look{ 60.0f, -100.0f }, Look{ -50.0f, 200.0f }, Look{ 89.0f, 10.0f } }) {
		look(where.height, where.around);
		render();
		for (std::uint32_t y = 1; y < kSize; y += 6)
			for (std::uint32_t x = 1; x < kSize; x += 6) {
				const Vec3 direction = directionOf(rotation(), static_cast<float>(x), static_cast<float>(y));
				const float angle = std::acos(direction.y);
				if (std::abs(angle - horizon) < 0.01f)
					continue;	// too close to say which side it is on
				float around = std::abs(std::atan2(direction.x, direction.z) - toRadians(40.0f));
				if (around > kPi)
					around = 2.0f * kPi - around;
				const float row = angle < horizon ? 53.0f * (1.0f - std::sqrt(1.0f - angle / horizon))
					: 54.0f + 53.0f * std::sqrt((angle - horizon) / (kPi - horizon));
				const float column = around / kPi * 191.0f;
				const std::uint32_t left = std::min(static_cast<std::uint32_t>(column), 190u);
				const std::uint32_t top = std::min(static_cast<std::uint32_t>(row), 106u);
				const float s = column - static_cast<float>(left);
				const float t = row - static_cast<float>(top);
				const Vec3 expected = (view.at(left, top) * (1.0f - s) + view.at(left + 1, top) * s) * (1.0f - t)
					+ (view.at(left, top + 1) * (1.0f - s) + view.at(left + 1, top + 1) * s) * t;
				expectClose(drawn.at(x, y), expected, 0.02f, std::to_string(where.height) + " degrees up, pixel " + std::to_string(x) + ", " + std::to_string(y));
			}
	}
}

TEST_F(D3D12Sky, TheDiscHasThePlaceTheSizeAndTheLightOfTheSun)
{
	constexpr float kAngle = 12.0f;	// far larger than the real one, to count its pixels
	Light& sun = makeSun(30.0f, 15.0f);
	sun.setSourceAngle(toRadians(kAngle));
	look(20.0f, 10.0f);
	render();
	const Image with = drawn;
	sun.setSourceAngle(0.0f);
	render();

	const Vec3 toSun = forwardOf(lookingAt(30.0f, 15.0f));
	const float radius = toRadians(kAngle / 2.0f);
	const Vec3 left = sunTransmittance(0.002f, toSun.y, 1.0f);
	int inside = 0;
	Vec3 received(0.0f);	// by a surface that faces the sun
	for (std::uint32_t y = 0; y < kSize; ++y)
		for (std::uint32_t x = 0; x < kSize; ++x) {
			const Vec3 direction = directionOf(rotation(), static_cast<float>(x), static_cast<float>(y));
			const float away = std::acos(std::min(direction.dotProduct(toSun), 1.0f));
			const Vec3 added = with.at(x, y) - drawn.at(x, y);
			if (away > radius + 0.003f) {
				EXPECT_EQ(added, Vec3(0.0f)) << x << ", " << y;
			}
			else if (away < radius - 0.003f) {
				++inside;
				EXPECT_GT(added.x, 1.0f) << x << ", " << y;
			}
			// What a pixel covers, seen from the camera.
			const float cosine = direction.dotProduct(forwardOf(rotation()));
			received += added * (4.0f / (kSize * kSize) * cosine * cosine * cosine * direction.dotProduct(toSun));
		}
	EXPECT_GT(inside, 30);
	expectClose(received, left, 0.06f, "the light of the disc");
}

TEST_F(D3D12Sky, TheRealSunIsAsBrightAsTheImageCanHold)
{
	makeSun(40.0f, 0.0f, 120'000.0f);
	look(40.0f, 0.0f);
	// The centre of the image is between four pixels, and the sun is smaller than one: brought to the centre of one.
	camera->setFieldOfView(toRadians(2.0f));
	render();
	EXPECT_EQ(drawn.at(kSize / 2, kSize / 2), Vec3(65504.0f));
	EXPECT_LT(drawn.at(2, 2).x, 65504.0f);
	for (const Vec3& pixel : screen.pixels)
		for (std::size_t c = 0; c < 3; ++c)
			ASSERT_TRUE(pixel[c] >= 0.0f && pixel[c] <= 1.0f);
}

TEST_F(D3D12Sky, AnObjectHidesIt)
{
	makeSun(40.0f, 180.0f);
	makeObject(lattice::renderer::makeCube(), Vec3(0.0f, 2.0f, 2.0f), Vec3(0.0f), Vec3(5.0f, 6.0f, 7.0f));
	render();
	const Image with = drawn;
	const Image motionWith = motion;
	skyNode->setActive(false);
	render();
	int objects = 0;
	for (std::size_t i = 0; i < with.pixels.size(); ++i) {
		if (drawn.pixels[i] == kBackground.xyz()) {
			EXPECT_NE(with.pixels[i], kBackground.xyz());
			EXPECT_GT(with.pixels[i].z, 0.0f);
			continue;
		}
		++objects;
		EXPECT_NEAR(with.pixels[i].x, 5.0f, 0.2f);
		EXPECT_EQ(motionWith.pixels[i], motion.pixels[i]);
	}
	EXPECT_NEAR(objects, 455, 50);	// a face of 1 metre at 1.5 metres: a third of the image on each side
}

TEST_F(D3D12Sky, TheSunLosesWhatTheAirTakes)
{
	makeSun(30.0f, 0.0f, 10.0f).setCastsShadows(false);
	makeObject(lattice::renderer::makePlane(20.0f, 20.0f), Vec3(0.0f), Vec3(1.0f));
	look(-90.0f, 0.0f);
	// Far from the floor, towards the sun: with it, only the light of the sky is left. The sky goes through it.
	Node& cloud = makeObject(lattice::renderer::makeCube(), Vec3(0.0f), Vec3(1.0f));
	cloud.transform()->setScale(Vec3(2.0f));
	sunNode->getComponent<Light>()->setCastsShadows(true);
	const auto fromSun = [&](float height) {
		cloud.transform()->setPosition(Vec3(0.0f, 0.0f, 0.0f) + forwardOf(lookingAt(height, 0.0f)) * 4.0f);
		cloud.setActive(false);
		render();
		const Vec3 all = drawn.at(kSize / 2, kSize / 2);
		cloud.setActive(true);
		render();
		return all - drawn.at(kSize / 2, kSize / 2);
	};
	for (const float height : { 60.0f, 30.0f, 10.0f, 3.0f }) {
		putSun(height, 0.0f);
		skyNode->setActive(true);
		const Vec3 with = fromSun(height);
		skyNode->setActive(false);
		const Vec3 without = fromSun(height);
		expectClose(with, without * sunTransmittance(0.002f, std::sin(toRadians(height)), 1.0f), 0.02f, std::to_string(height) + " degrees");
	}
	// Under the horizon, a floor that faces up gets nothing anyway: this one is turned towards the sun.
	putSun(-10.0f, 0.0f);
	look(0.0f, 180.0f);
	Node& wall = makeObject(lattice::renderer::makePlane(20.0f, 20.0f), Vec3(0.0f, 2.0f, -3.0f), Vec3(1.0f));
	wall.transform()->setRotation(Quat::fromEuler(toRadians(90.0f), 0.0f, 0.0f));
	cloud.setActive(false);
	sunNode->getComponent<Light>()->setCastsShadows(false);	// the floor would stop it
	render();
	EXPECT_GT(drawn.at(kSize / 2, kSize / 2).x, 0.1f);
	skyNode->setActive(true);
	render();
	EXPECT_LT(drawn.at(kSize / 2, kSize / 2).x, 0.001f);	// what is left of the light of the sky
}

TEST_F(D3D12Sky, TheOtherDirectionalLightsDoNotChange)
{
	makeSun(-10.0f, 0.0f, 10.0f);	// it is night
	Node& moon = scene->createNode("moon");
	moon.addComponent<Transform>(Vec3(0.0f), lookingAt(-5.0f, 0.0f));
	moon.addComponent<Light>(LightType::Directional).setIntensity(5.0f);
	makeObject(lattice::renderer::makePlane(20.0f, 20.0f), Vec3(0.0f), Vec3(1.0f));
	look(-90.0f, 0.0f);
	render();
	Vec3 with = drawn.at(kSize / 2, kSize / 2);
	EXPECT_GT(with.x, 0.01f);
	moon.setActive(false);
	render();
	with -= drawn.at(kSize / 2, kSize / 2);	// without what is left of the light of the sky
	moon.setActive(true);
	skyNode->setActive(false);
	sunNode->setActive(false);
	render();
	expectClose(with, drawn.at(kSize / 2, kSize / 2), 0.002f, "the moon");

	// The sky stays dark: the moon does not light it.
	skyNode->setActive(true);
	sunNode->setActive(true);
	look(60.0f, 0.0f);
	render();
	EXPECT_LT(drawn.at(kSize / 2, kSize / 2).z, 5.0f * 0.001f);
}

TEST_F(D3D12Sky, IsBlackWithoutASun)
{
	look(0.0f, 0.0f);
	render();
	for (const Vec3& pixel : drawn.pixels)
		ASSERT_EQ(pixel, Vec3(0.0f));
}

TEST_F(D3D12Sky, TheFirstOneEnabledIsUsed)
{
	makeSun(40.0f, 0.0f);
	look(30.0f, 90.0f);
	render();
	const Image alone = drawn;
	Logger::getInstance().flush();
	EXPECT_TRUE(warnings.empty());

	scene->createNode("another").addComponent<Sky>().setHaze(8.0f);
	render(2);
	EXPECT_EQ(drawn.pixels, alone.pixels);
	Logger::getInstance().flush();
	EXPECT_EQ(warnings.size(), 1u);	// once, not at each image
	skyNode->setActive(false);
	render();
	EXPECT_NE(drawn.pixels, alone.pixels);
	skyNode->setActive(true);	// now the last one enabled
	const Image hazy = drawn;
	render();
	EXPECT_EQ(drawn.pixels, hazy.pixels);
}

TEST_F(D3D12Sky, OnlyTheRotationOfTheCameraMovesIt)
{
	makeSun(40.0f, 0.0f);
	look(10.0f, 20.0f);
	render();
	camera->node().transform()->setPosition(Vec3(5.0f, 2.0f, -3.0f));
	render();
	for (const Vec3& moved : motion.pixels) {
		ASSERT_NEAR(moved.x, 0.0f, 1e-5f);
		ASSERT_NEAR(moved.y, 0.0f, 1e-5f);
	}

	const auto before = rotation().toRotationMatrix();
	look(7.0f, 25.0f);
	render();
	for (std::uint32_t y = 0; y < kSize; y += 9)
		for (std::uint32_t x = 0; x < kSize; x += 9) {
			const Vec3 direction = directionOf(rotation(), static_cast<float>(x), static_cast<float>(y));
			const float depth = direction.dotProduct(before[2]);
			const float previousX = 0.5f + 0.5f * direction.dotProduct(before[0]) / depth;
			const float previousY = 0.5f - 0.5f * direction.dotProduct(before[1]) / depth;
			EXPECT_NEAR(motion.at(x, y).x, previousX - (static_cast<float>(x) + 0.5f) / kSize, 1e-3f) << x << ", " << y;
			EXPECT_NEAR(motion.at(x, y).y, previousY - (static_cast<float>(y) + 0.5f) / kSize, 1e-3f) << x << ", " << y;
		}
}

// Less than a metre changes nothing: the sky is not computed again.
TEST_F(D3D12Sky, ASmallMoveOfTheCameraDoesNotChangeIt)
{
	makeSun(5.0f, 0.0f);
	render();
	const Image before = drawn;
	camera->node().transform()->setPosition(Vec3(0.0f, 2.3f, 0.0f));
	render();
	EXPECT_EQ(drawn.pixels, before.pixels);
	camera->node().transform()->setPosition(Vec3(0.0f, 3000.0f, 0.0f));
	render();
	EXPECT_NE(drawn.pixels, before.pixels);
	camera->node().transform()->setPosition(Vec3(0.0f, -50.0f, 0.0f));	// under the ground: as on it
	render();
	const Image under = drawn;
	camera->node().transform()->setPosition(Vec3(0.0f, 0.0f, 0.0f));
	render();
	EXPECT_EQ(drawn.pixels, under.pixels);
}

// In the shade at noon, only the sky gives light: everything there is blue, and a metal reflects it.
TEST_F(D3D12Sky, LightsTheObjects)
{
	makeSun(60.0f, 180.0f).setCastsShadows(true);
	makeObject(lattice::renderer::makePlane(20.0f, 20.0f), Vec3(0.0f), Vec3(1.0f));
	Node& roof = makeObject(lattice::renderer::makeCube(), forwardOf(lookingAt(60.0f, 180.0f)) * 6.0f, Vec3(1.0f));
	roof.transform()->setScale(Vec3(4.0f));
	look(-90.0f, 0.0f);
	render();
	const Vec3 shade = drawn.at(kSize / 2, kSize / 2);
	EXPECT_GT(shade.x, 0.0f);
	EXPECT_GT(shade.z, shade.x * 1.5f);
	// About a fifth of the light of the sun at this hour: 0.1 lux out of 1.
	EXPECT_GT(shade.y * kPi, 0.05f);
	EXPECT_LT(shade.y * kPi, 0.25f);

	// Both are added.
	renderer->setAmbientLight({ Vec3(kPi), Vec3(kPi) });
	render();
	EXPECT_NEAR(drawn.at(kSize / 2, kSize / 2).y - shade.y, 1.0f, 0.01f);
	skyNode->setActive(false);
	sunNode->setActive(false);
	render();
	EXPECT_NEAR(drawn.at(kSize / 2, kSize / 2).y, 1.0f, 0.01f);
}

// A mirror that stands in front of the camera shows the sky behind it.
TEST_F(D3D12Sky, IsSeenInAMirror)
{
	makeSun(30.0f, 60.0f).setCastsShadows(false);
	const MaterialHandle metal = renderer->createStandardMaterial("Mirror");
	renderer->material(metal)->set("metallic", 1.0f);
	renderer->material(metal)->set("roughness", 0.0f);
	Node& mirror = scene->createNode("mirror");
	mirror.addComponent<Transform>(Vec3(0.0f, 2.0f, 1.0f), Quat::fromEuler(toRadians(-90.0f), 0.0f, 0.0f));	// it faces -Z
	mirror.addComponent<MeshRenderer>(renderer->createMesh(lattice::renderer::makePlane(4.0f, 4.0f), "Mirror"), metal);
	sunNode->getComponent<Light>()->setSourceAngle(0.0f);	// no disc
	render();
	const Image reflection = drawn;
	mirror.setActive(false);
	look(0.0f, 180.0f);
	render();
	for (std::uint32_t y = 4; y < kSize; y += 8)
		for (std::uint32_t x = 4; x < kSize; x += 8) {
			// Left and right are swapped. The sun itself shines in the mirror: not near it.
			const Vec3 direction = directionOf(rotation(), static_cast<float>(kSize - 1 - x), static_cast<float>(y));
			if (direction.dotProduct(forwardOf(lookingAt(30.0f, 60.0f))) > 0.8f || std::abs(direction.y) < 0.03f)
				continue;
			expectClose(reflection.at(x, y), drawn.at(kSize - 1 - x, y), 0.05f, "pixel " + std::to_string(x) + ", " + std::to_string(y));
		}
}

// The disc and the horizon are the only edges of the sky: they must not spread when the camera turns.
TEST_F(D3D12Sky, StaysSharpWhenTheCameraTurns)
{
	makeSun(12.0f, 0.0f, 0.05f).setSourceAngle(toRadians(14.0f));	// below 1: half a disc in a pixel gives half its light
	camera->setAntiAliasing(AntiAliasing::Temporal);
	const auto brightPixels = [this] {
		return std::count_if(screen.pixels.begin(), screen.pixels.end(), [](const Vec3& pixel) { return pixel.x > 0.4f; });
	};
	look(5.0f, 0.0f);
	render(32);
	const Image still = screen;
	const auto stillCount = brightPixels();
	EXPECT_NEAR(static_cast<double>(stillCount), 50.0, 6.0);	// a circle of 4 pixels

	for (int i = 24; i >= 0; --i) {
		look(5.0f, static_cast<float>(i) * 0.7f);
		render();
	}
	EXPECT_NEAR(static_cast<double>(brightPixels()), static_cast<double>(stillCount), static_cast<double>(stillCount) * 0.08);
	float sum = 0.0f;
	for (std::size_t i = 0; i < screen.pixels.size(); ++i)
		sum += std::abs(screen.pixels[i].x - still.pixels[i].x);
	EXPECT_LT(sum / static_cast<float>(screen.pixels.size()), 0.0015f);	// 0.0006 here, and 0.0033 if the sky had no motion
}

TEST_F(D3D12Sky, TheAutomaticExposureCountsIt)
{
	makeSun(40.0f, 180.0f, 120'000.0f);
	look(45.0f, 0.0f);
	camera->setExposure(5.0f);
	camera->setExposureMode(ExposureMode::Automatic);
	render(8);
	// A clear sky is a few thousand cd/m2: log2(3000 * 8) is about 14.5.
	EXPECT_GT(camera->currentExposure(), 12.0f);
	EXPECT_LT(camera->currentExposure(), 16.0f);

	skyNode->setActive(false);
	camera->setExposure(5.0f);
	camera->resetExposure();
	const float before = camera->currentExposure();
	render(8);
	EXPECT_EQ(camera->currentExposure(), before);	// a background of one colour is not a light
}
