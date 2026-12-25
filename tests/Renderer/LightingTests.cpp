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
#include <tuple>
#include <utility>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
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
#include "Renderer/Light.h"
#include "Renderer/MeshRenderer.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0021, steps 8 to 10: the lights, the shading model and the normal maps. The pixels are compared with the same formulas,
// computed here. The tests of drawing need a GPU that runs Direct3D 12; on a machine without one (CI), they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::Camera;
	using lattice::renderer::Light;
	using lattice::renderer::LightType;
	using lattice::renderer::MaterialHandle;
	using lattice::renderer::MeshHandle;
	using lattice::renderer::MeshRenderer;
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
	const Vec3 kWhite(1.0f, 1.0f, 1.0f);
	const Vec3 kWallNormal(0.0f, 0.0f, -1.0f);
	const Vec3 kEye(0.0f, 0.0f, -2.0f);
	const Vec3 kRed(1.0f, 0.0f, 0.0f);

	class CaptureSink : public lattice::logging::Sink {
	public:
		explicit CaptureSink(std::vector<std::string>& errors) : _errors(errors) {}
		void write(Level level, Category category, std::string_view msg, std::string_view) override
		{
			if (category == Category::Renderer && level >= Level::Warn)
				_errors.emplace_back(msg);
		}
	private:
		std::vector<std::string>& _errors;
	};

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

	Vec3 multiply(const Vec3& a, const Vec3& b) { return Vec3(a.x * b.x, a.y * b.y, a.z * b.z); }

	struct Look {
		Vec3 baseColor;
		float metallic;
		float roughness;
	};

	// The part of the light coming from toLight that leaves towards toCamera, times the cosine: the
	// formulas of ADR-0021, section 8, written from their definitions and in double precision.
	Vec3 reflected(const Look& look, const Vec3& normal, const Vec3& toCamera, const Vec3& toLight)
	{
		const double nl = normal.dotProduct(toLight);
		if (nl <= 0.0)
			return Vec3(0.0f, 0.0f, 0.0f);
		const double nv = std::max(static_cast<double>(normal.dotProduct(toCamera)), 1e-4);
		const Vec3 halfway = (toLight + toCamera).normalisedCopy();
		const double nh = std::min(static_cast<double>(normal.dotProduct(halfway)), 1.0);
		const double vh = std::min(static_cast<double>(toCamera.dotProduct(halfway)), 1.0);
		const double alpha = std::pow(std::max(look.roughness, 0.045f), 2.0);
		const double a2 = alpha * alpha;

		const double d = a2 / (std::numbers::pi * std::pow(nh * nh * (a2 - 1.0) + 1.0, 2.0));
		const auto lambda = [a2](double cosine) {
			return (std::sqrt(1.0 + a2 * (1.0 - cosine * cosine) / (cosine * cosine)) - 1.0) / 2.0;
		};
		const double g = 1.0 / (1.0 + lambda(nl) + lambda(nv));
		const auto channel = [&](float base) {
			const double f0 = 0.04 * (1.0 - look.metallic) + base * look.metallic;
			const auto fresnel = [f0](double cosine) { return f0 + (1.0 - f0) * std::pow(1.0 - cosine, 5.0); };
			const double diffuse = (1.0 - fresnel(nl)) * (1.0 - fresnel(nv)) * base * (1.0 - look.metallic) / std::numbers::pi;
			return static_cast<float>((d * g * fresnel(vh) / (4.0 * nl * nv) + diffuse) * nl);
		};
		return Vec3(channel(look.baseColor.x), channel(look.baseColor.y), channel(look.baseColor.z));
	}

	void expectNear(const Vec3& actual, const Vec3& expected, float epsilon = 1e-4f)
	{
		EXPECT_NEAR(actual.x, expected.x, epsilon);
		EXPECT_NEAR(actual.y, expected.y, epsilon);
		EXPECT_NEAR(actual.z, expected.z, epsilon);
	}

	// A camera 2 metres in front of the origin, looking at it, in an image of 16 x 16 pixels. Its field
	// of view is 90 degrees: at a distance d, the image is 2 d metres wide.
	class D3D12Lighting : public ::testing::Test {
	protected:
		static constexpr std::uint32_t kSize = 16;

		[[nodiscard]] virtual Format depthFormat() const { return Format::D32Float; }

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
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);
			renderer = std::make_unique<Renderer>(*device, lattice::renderer::RendererDesc{ Format::RGBA16Float, depthFormat() });
			scene = std::make_unique<Scene>();
			scene->addSystem(*renderer);
			// Missing in Release: the messages are then not checked.
			if (SUCCEEDED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&_messages))))
				_messages->ClearStoredMessages();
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
				expectNoDebugMessage();
			}
			_messages.Reset();
			list.reset();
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
			camera.setAntiAliasing(lattice::renderer::AntiAliasing::None);	// each image stands alone
			camera.setFieldOfView(kPi / 2.0f);
			camera.setExposure(-std::log2(1.2f));	// light is multiplied by 1
			return camera;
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
			const bool hasScene = renderer->activeCamera() != nullptr;

			device->beginFrame();
			list->begin();
			renderer->render(*list, { target, depth, width, height, background }, alpha);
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

		// A directional light that shines along direction.
		Light& makeLight(const Vec3& direction, float lux)
		{
			return makeLight(LightType::Directional, Vec3(5.0f, 5.0f, 5.0f), direction, lux);
		}

		Light& makePoint(const Vec3& position, float lumens)
		{
			return makeLight(LightType::Point, position, Vec3::UNIT_Z, lumens);
		}

		Light& makeLight(LightType type, const Vec3& position, const Vec3& direction, float intensity)
		{
			const Vec3 forward = direction.normalisedCopy();
			const Vec3 axis = Vec3::UNIT_Z.crossProduct(forward);
			Node& node = scene->createNode("light");
			const float angle = std::acos(std::clamp(forward.z, -1.0f, 1.0f));
			node.addComponent<Transform>(position, axis.length() < 1e-6f
				? Quat::fromAxisAngle(Vec3::UNIT_X, angle) : Quat::fromAxisAngle(axis.normalisedCopy(), angle));
			Light& light = node.addComponent<Light>(type);
			light.setIntensity(intensity);
			return light;
		}

		// A wall that fills the image, at z = 0, turned around the X axis: its normal is (0, 0, -1) at 0
		// and (0, 1, 0) at 90 degrees.
		MaterialHandle makeWall(const Look& look, float degrees = 0.0f)
		{
			const MaterialHandle material = renderer->createStandardMaterial("Wall");
			setLook(material, look);
			Node& node = scene->createNode("wall");
			node.addComponent<Transform>(Vec3(0.0f, 0.0f, 0.0f), Quat::fromAxisAngle(Vec3::UNIT_X, lattice::math::toRadians(degrees - 90.0f)));
			node.addComponent<MeshRenderer>(renderer->createMesh(lattice::renderer::makePlane(50.0f, 50.0f), "Wall"), material);
			return material;
		}

		void setLook(MaterialHandle material, const Look& look)
		{
			renderer->material(material)->set("baseColor", Vec4(look.baseColor, 1.0f));
			renderer->material(material)->set("metallic", look.metallic);
			renderer->material(material)->set("roughness", look.roughness);
		}

		// A normal map of one pixel, everywhere the same.
		TextureHandle flatImage(std::uint8_t red, std::uint8_t green, std::uint8_t blue)
		{
			const std::array<std::uint8_t, 4> pixel{ red, green, blue, 255 };
			const lattice::rhi::TextureLevel level{ pixel.data() };
			lattice::rhi::TextureDesc desc;
			desc.usage = lattice::rhi::TextureUsage::Sampled;
			desc.format = Format::RGBA8Unorm;
			desc.width = 1;
			desc.height = 1;
			desc.levels = { &level, 1 };
			return device->createTexture(desc);
		}

		// Every pixel of a wall at z = 0 is lit as if its normal was this one.
		void expectNormal(const Look& look, const Vec3& normal, const Vec3& toLight, float lux)
		{
			for (std::uint32_t y = 0; y < kSize; ++y)
				for (std::uint32_t x = 0; x < kSize; ++x) {
					const Vec3 expected = reflected(look, normal, (kEye - wallAt(x, y)).normalisedCopy(), toLight) * lux;
					SCOPED_TRACE(testing::Message() << "pixel " << x << ", " << y);
					expectNear(at(x, y), expected, 0.001f + expected.x * 0.01f);
				}
		}

		// The point of the wall, not turned, seen by the middle of a pixel.
		static Vec3 wallAt(std::uint32_t x, std::uint32_t y)
		{
			const float half = static_cast<float>(kSize) / 2.0f;
			return Vec3(((static_cast<float>(x) + 0.5f) / half - 1.0f) * 2.0f, (1.0f - (static_cast<float>(y) + 0.5f) / half) * 2.0f, 0.0f);
		}

		std::vector<std::string> errors;
		float alpha = 1.0f;	// between the last two fixed steps
		Vec4 background{ 0.0f, 0.0f, 0.0f, 1.0f };
		ReadbackData image;
		ReadbackData screen;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
		std::unique_ptr<Renderer> renderer;
		std::unique_ptr<Scene> scene;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel{ Level::Info };
	};
}

// --- The component ---

TEST(RendererLight, Defaults)
{
	Scene scene;
	const Light& light = scene.createNode("sun").addComponent<Light>();
	EXPECT_EQ(light.type(), LightType::Directional);
	EXPECT_EQ(light.intensity(), 100'000.0f);
	expectNear(light.color(), kWhite);
	expectNear(light.direction(), Vec3::UNIT_Z);
	EXPECT_NE(light.node().transform(), nullptr);	// added with it
}

TEST(RendererLight, ShinesAlongItsNode)
{
	Scene scene;
	Node& parent = scene.createNode("parent");
	parent.addComponent<Transform>(Vec3(1.0f, 2.0f, 3.0f), Quat::fromAxisAngle(Vec3::UNIT_Y, kPi / 2.0f), Vec3(5.0f, 5.0f, 5.0f));
	const Light& light = scene.createNode("sun", parent).addComponent<Light>();
	expectNear(light.direction(), Vec3::UNIT_X);
	scene.update(0.02f);	// without a Renderer, nothing happens
}

// --- The model, alone ---

TEST(RendererShading, NoEnergyIsCreated)
{
	// By reciprocity, the light that leaves towards one direction, when 1 comes from everywhere, is also
	// all that is reflected of a ray from this direction. White surfaces: never more than what they get,
	// and most of it unless rough metals, whose light reflected several times is not in the model.
	const Vec3 normal = Vec3::UNIT_Y;
	for (const float metallic : { 0.0f, 0.5f, 1.0f })
		for (const float roughness : { 0.2f, 0.5f, 1.0f })
			for (const float viewAngle : { 0.0f, 0.8f, 1.2f, 1.4f, 1.5f }) {
				const Vec3 toCamera(std::sin(viewAngle), std::cos(viewAngle), 0.0f);
				double sum = 0.0;
				constexpr int kRings = 200;
				constexpr int kSides = 400;
				for (int ring = 0; ring < kRings; ++ring) {
					const float theta = (static_cast<float>(ring) + 0.5f) / kRings * kPi / 2.0f;
					for (int side = 0; side < kSides; ++side) {
						const float phi = (static_cast<float>(side) + 0.5f) / kSides * 2.0f * kPi;
						const Vec3 toLight(std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi));
						sum += reflected({ kWhite, metallic, roughness }, normal, toCamera, toLight).x * std::sin(theta);
					}
				}
				const double total = sum * (kPi / 2.0 / kRings) * (2.0 * kPi / kSides);
				EXPECT_LE(total, 1.005) << "metallic " << metallic << ", roughness " << roughness << ", angle " << viewAngle;
				EXPECT_GE(total, 0.25) << "metallic " << metallic << ", roughness " << roughness << ", angle " << viewAngle;
			}
}

// --- The model, on the GPU ---

TEST_F(D3D12Lighting, FacingTheLightAndTheCamera)
{
	// Everything in one line: D = 1 / (pi a^2), V = 1/4, F = F0. The middle of the image is 4 pixels, all
	// close enough to it with a rough surface.
	makeCamera();
	const MaterialHandle wall = makeWall({ kWhite, 0.0f, 1.0f });
	makeLight(Vec3::UNIT_Z, 10.0f);
	update();
	render();
	expectNear(middle(), kWhite * (10.0f * (0.96f * 0.96f + 0.04f / 4.0f) / kPi), 0.03f);
	setLook(wall, { Vec3(0.5f, 0.25f, 0.0f), 1.0f, 1.0f });
	render();
	expectNear(middle(), Vec3(0.5f, 0.25f, 0.0f) * (10.0f / 4.0f / kPi), 0.01f);	// a metal gives its colour to the reflection
}

TEST_F(D3D12Lighting, ThePixelsAreTheComputedValues)
{
	makeCamera();
	const MaterialHandle wall = makeWall({ kWhite, 0.0f, 1.0f });
	Light& light = makeLight(Vec3(0.4f, -0.3f, 1.0f), 5.0f);
	light.setColor(Vec3(1.0f, 0.5f, 0.25f));
	const Vec3 toLight = -light.direction();
	for (const Look& look : { Look{ Vec3(0.8f, 0.4f, 0.1f), 0.0f, 1.0f }, Look{ Vec3(0.8f, 0.4f, 0.1f), 0.0f, 0.4f },
			Look{ Vec3(0.9f, 0.6f, 0.2f), 1.0f, 0.3f }, Look{ Vec3(0.9f, 0.6f, 0.2f), 1.0f, 0.7f },
			Look{ Vec3(0.5f, 0.5f, 0.5f), 0.5f, 0.2f }, Look{ kBlack, 0.0f, 0.5f } }) {
		setLook(wall, look);
		update();
		render();
		for (std::uint32_t y = 0; y < kSize; ++y)
			for (std::uint32_t x = 0; x < kSize; ++x) {
				const Vec3 toCamera = (kEye - wallAt(x, y)).normalisedCopy();
				const Vec3 expected = multiply(reflected(look, kWallNormal, toCamera, toLight), Vec3(5.0f, 2.5f, 1.25f));
				SCOPED_TRACE(testing::Message() << "pixel " << x << ", " << y << ", metallic " << look.metallic << ", roughness " << look.roughness);
				expectNear(at(x, y), expected, 0.001f + expected.x * 0.005f);
			}
	}
}

TEST_F(D3D12Lighting, AMetalOnlyReflects)
{
	makeCamera();
	const MaterialHandle wall = makeWall({ kWhite, 1.0f, 0.2f });
	makeLight(Vec3(1.0f, 0.0f, 1.0f), 100.0f);	// its reflection leaves to the right, far from the camera
	update();
	render();
	const float metal = at(12, 8).x;
	setLook(wall, { kWhite, 0.0f, 0.2f });
	render();
	EXPECT_LT(metal, 1.0f);
	EXPECT_GT(at(12, 8).x, 10.0f);
}

TEST_F(D3D12Lighting, AMirrorDoesNotBreakTheImage)
{
	// The smoothest surface, right in front of the light: very bright, but still a number.
	makeCamera();
	makeWall({ kWhite, 1.0f, 0.0f });
	makeLight(Vec3::UNIT_Z, 1.0f);
	update();
	render(17, 17);	// one pixel exactly in the middle
	const Vec3 center = middle();
	EXPECT_TRUE(std::isfinite(center.x));
	EXPECT_GT(center.x, 1000.0f);
	expectNear(screenMiddle(), kWhite, 0.001f);
	expectNear(at(1, 1), kBlack, 0.01f);
}

TEST_F(D3D12Lighting, FromBehindOrDisabledALightDoesNothing)
{
	makeCamera();
	makeWall({ kWhite, 0.0f, 0.5f });
	Light& behind = makeLight(Vec3(0.1f, 0.0f, -1.0f), 100.0f);
	update();
	render();
	expectNear(middle(), kBlack);
	Light& front = makeLight(Vec3::UNIT_Z, 1.0f);
	render();
	EXPECT_GT(middle().x, 0.1f);
	front.node().setActive(false);
	render();
	expectNear(middle(), kBlack);
	behind.node().transform()->setRotation(Quat::IDENTITY);	// turned
	render();
	EXPECT_GT(middle().x, 10.0f);
	scene->destroy(behind.node());
	update();
	render();
	expectNear(middle(), kBlack);
}

TEST_F(D3D12Lighting, TheExposureAppliesToTheLight)
{
	Camera& camera = makeCamera();
	makeWall({ kWhite, 0.0f, 1.0f });
	makeLight(Vec3::UNIT_Z, 100'000.0f);	// the sun
	camera.setExposure(15.0f);
	update();
	render();
	// A white wall in full sun, with the exposure made for it: close to 1.
	const Vec3 sunny = middle();
	EXPECT_GT(sunny.x, 0.5f);
	EXPECT_LT(sunny.x, 1.2f);
	camera.setExposure(16.0f);
	render();
	expectNear(middle(), sunny * 0.5f, 0.001f);
}

// --- Several lights ---

TEST_F(D3D12Lighting, LightsAddUp)
{
	makeCamera();
	makeWall({ kWhite, 0.0f, 0.5f });
	Light& red = makeLight(Vec3(0.5f, 0.0f, 1.0f), 2.0f);
	red.setColor(kRed);
	update();
	render();
	const Vec3 first = at(4, 5);
	red.node().setActive(false);
	Light& blue = makeLight(Vec3(-0.5f, 0.2f, 1.0f), 3.0f);
	blue.setColor(Vec3(0.0f, 0.0f, 1.0f));
	render();
	const Vec3 second = at(4, 5);
	red.node().setActive(true);
	render();
	EXPECT_GT(first.x, 0.1f);
	EXPECT_GT(second.z, 0.1f);
	expectNear(at(4, 5), first + second, 0.002f);
}

TEST_F(D3D12Lighting, OnlyTheFourStrongestAreUsed)
{
	makeCamera();
	makeWall({ kWhite, 0.0f, 1.0f });
	std::vector<Light*> lights;
	for (const float lux : { 4.0f, 1.0f, 8.0f, 2.0f })
		lights.push_back(&makeLight(Vec3::UNIT_Z, lux));
	update();
	render();
	const float perLux = middle().x / 15.0f;
	makeLight(Vec3::UNIT_Z, 0.0f);	// gives nothing: it takes no place
	render();
	EXPECT_NEAR(middle().x, 15.0f * perLux, 0.01f);

	Light& strong = makeLight(Vec3::UNIT_Z, 20.0f);
	strong.setColor(Vec3(0.5f, 0.5f, 0.5f));	// 10 lux: the one of 1 is ignored
	for (int i = 0; i < 3; ++i) {
		render();
		EXPECT_NEAR(middle().x, 24.0f * perLux, 0.02f);
	}
	expectErrors({ "5 directional lights: only the 4 strongest" });	// once
}

// --- Ambient ---

TEST_F(D3D12Lighting, TheAmbientLightDependsOnTheNormal)
{
	Camera& camera = makeCamera();
	makeWall({ Vec3(0.5f, 1.0f, 1.0f), 0.0f, 0.5f }, 30.0f);	// its normal is (0, 1/2, -0.87)
	renderer->setAmbientLight({ Vec3(0.0f, 0.0f, 4.0f), Vec3(4.0f, 0.0f, 0.0f) });
	update();
	render();
	// Three quarters of the sky, one quarter of the ground.
	expectNear(middle(), Vec3(0.5f * 1.0f, 0.0f, 3.0f) / kPi, 0.001f);
	camera.setExposure(camera.exposure() + 1.0f);
	render();
	expectNear(middle(), Vec3(0.25f, 0.0f, 1.5f) / kPi, 0.001f);
}

TEST_F(D3D12Lighting, AMetalIsDarkUnderTheAmbientLight)
{
	makeCamera();
	makeWall({ kWhite, 1.0f, 0.5f });
	renderer->setAmbientLight({ kWhite, kWhite });
	update();
	render();
	expectNear(middle(), kBlack);
}

TEST_F(D3D12Lighting, WithoutLightEverythingIsBlack)
{
	makeCamera();
	makeWall({ kWhite, 0.0f, 0.5f });
	update();
	render();
	expectNear(middle(), kBlack);
}

// --- Point lights ---

TEST(RendererLight, DefaultsOfABulbAndATorch)
{
	const Light point(LightType::Point);
	EXPECT_EQ(point.intensity(), 800.0f);	// lumens
	EXPECT_EQ(point.range(), 10.0f);
	const Light spot(LightType::Spot);
	EXPECT_EQ(spot.intensity(), 800.0f);
	EXPECT_NEAR(spot.innerAngle(), lattice::math::toRadians(20.0f), 1e-6f);
	EXPECT_NEAR(spot.outerAngle(), lattice::math::toRadians(30.0f), 1e-6f);
}

TEST_F(D3D12Lighting, APointLightDecreasesWithTheSquareOfTheDistance)
{
	makeCamera();
	const Look look{ kWhite, 0.0f, 1.0f };
	makeWall(look);
	Light& light = makePoint(Vec3(0.0f, 0.0f, -1.0f), 4.0f * kPi * 10.0f);	// 10 candelas
	light.setRange(1000.0f);	// too far to matter
	const float atOneMetre = reflected(look, kWallNormal, kWallNormal, kWallNormal).x * 10.0f;
	for (const float distance : { 1.0f, 2.0f, 4.0f }) {
		light.node().transform()->setPosition(Vec3(0.0f, 0.0f, -distance));
		update();
		render(17, 17);	// one pixel exactly in the middle
		EXPECT_NEAR(middle().x, atOneMetre / (distance * distance), atOneMetre * 0.002f) << distance;
	}
}

TEST_F(D3D12Lighting, APointLightStopsAtItsRange)
{
	makeCamera();
	makeWall({ kWhite, 0.0f, 1.0f });
	Light& light = makePoint(Vec3(0.0f, 0.0f, -2.0f), 10000.0f);
	const auto brightness = [&](float range) {
		light.setRange(range);
		update();
		render(17, 17);
		return middle().x;
	};
	const float unlimited = brightness(1000.0f);
	EXPECT_NEAR(brightness(4.0f), unlimited * std::pow(1.0f - 1.0f / 16.0f, 2.0f), unlimited * 0.003f);	// (1 - (d / r)^4)^2
	const float close = brightness(2.02f);	// almost there: already very low, so no edge can be seen
	EXPECT_GT(close, 0.0f);
	EXPECT_LT(close, unlimited * 0.01f);
	EXPECT_EQ(brightness(1.9f), 0.0f);
}

TEST_F(D3D12Lighting, ThePixelsOfAPointLightAreTheComputedValues)
{
	makeCamera();
	const Look look{ Vec3(0.8f, 0.4f, 0.1f), 0.3f, 0.4f };
	makeWall(look);
	const Vec3 position(0.5f, 0.7f, -1.0f);
	Light& light = makePoint(position, 4.0f * kPi);	// 1 candela
	light.setRange(3.0f);
	update();
	render();
	for (std::uint32_t y = 0; y < kSize; ++y)
		for (std::uint32_t x = 0; x < kSize; ++x) {
			const Vec3 path = position - wallAt(x, y);
			const float d2 = path.squaredLength();
			const float window = std::max(1.0f - d2 * d2 / 81.0f, 0.0f);
			const Vec3 expected = reflected(look, kWallNormal, (kEye - wallAt(x, y)).normalisedCopy(), path.normalisedCopy()) * (window * window / d2);
			SCOPED_TRACE(testing::Message() << "pixel " << x << ", " << y);
			expectNear(at(x, y), expected, 0.0005f + expected.x * 0.005f);
		}
}

TEST_F(D3D12Lighting, ALightOnASurfaceDoesNotBreakTheImage)
{
	makeCamera();
	makeWall({ kWhite, 0.0f, 0.5f });
	makePoint(Vec3(0.0f, 0.0f, 0.0f), 800.0f);
	update();
	render(17, 17);
	for (std::uint32_t y = 0; y < 17; ++y)
		for (std::uint32_t x = 0; x < 17; ++x)
			EXPECT_TRUE(std::isfinite(at(x, y).x));
}

// --- Spots ---

TEST_F(D3D12Lighting, ASpotOnlyLightsItsCone)
{
	makeCamera();
	const Look look{ kWhite, 0.0f, 1.0f };
	makeWall(look);
	const Vec3 position(0.2f, -0.1f, -2.0f);
	const Vec3 direction = Vec3(0.1f, 0.2f, 1.0f).normalisedCopy();
	Light& light = makeLight(LightType::Spot, position, direction, kPi * 5.0f);	// 5 candelas
	light.setAngles(0.2f, 0.5f);
	light.setRange(1000.0f);
	update();
	render(32, 32);
	int inside = 0, between = 0, outside = 0;
	for (std::uint32_t y = 0; y < 32; ++y)
		for (std::uint32_t x = 0; x < 32; ++x) {
			const Vec3 point(((static_cast<float>(x) + 0.5f) / 16.0f - 1.0f) * 2.0f, (1.0f - (static_cast<float>(y) + 0.5f) / 16.0f) * 2.0f, 0.0f);
			const Vec3 path = position - point;
			const float angle = std::acos(std::min(-path.normalisedCopy().dotProduct(direction), 1.0f));
			const float cone = std::clamp((std::cos(angle) - std::cos(0.5f)) / (std::cos(0.2f) - std::cos(0.5f)), 0.0f, 1.0f);
			++(angle < 0.2f ? inside : angle < 0.5f ? between : outside);
			const Vec3 expected = reflected(look, kWallNormal, (kEye - point).normalisedCopy(), path.normalisedCopy()) * (5.0f * cone * cone / path.squaredLength());
			SCOPED_TRACE(testing::Message() << "pixel " << x << ", " << y << ", angle " << angle);
			expectNear(at(x, y), expected, 0.001f + expected.x * 0.005f);
		}
	EXPECT_GT(inside, 20);
	EXPECT_GT(between, 50);
	EXPECT_GT(outside, 200);
}

TEST_F(D3D12Lighting, TheAnglesOfASpotDoNotChangeItsCentre)
{
	makeCamera();
	makeWall({ kWhite, 0.0f, 1.0f });
	Light& light = makeLight(LightType::Spot, Vec3(0.0f, 0.0f, -2.0f), Vec3::UNIT_Z, 100.0f);
	light.setAngles(0.1f, 0.2f);
	update();
	render(17, 17);
	const Vec3 narrow = middle();
	EXPECT_GT(narrow.x, 1.0f);
	light.setAngles(1.0f, 1.5f);
	render(17, 17);
	expectNear(middle(), narrow, 0.002f);
	light.setAngles(0.3f, 0.3f);	// a sharp edge is allowed
	render(17, 17);
	expectNear(middle(), narrow, 0.002f);
}

// --- The choice of the lights ---

TEST_F(D3D12Lighting, AnObjectKeepsItsEightStrongestLights)
{
	makeCamera();
	makeWall({ kWhite, 0.0f, 1.0f });
	// In a mixed order; 1 + 2 + ... + 10 = 55 without the limit, and 52 with it.
	for (const float lumens : { 3.0f, 9.0f, 1.0f, 7.0f, 10.0f, 5.0f, 2.0f, 8.0f, 4.0f, 6.0f })
		makePoint(Vec3(0.0f, 0.0f, -1.0f), lumens * 10.0f).setRange(100.0f);
	update();
	render();
	const Vec3 all = middle();
	EXPECT_EQ(renderer->stats().localLights, 10u);
	while (Node* node = scene->root().findChild("light")) {
		scene->destroy(*node);
		scene->flushDestroyed();
	}
	makePoint(Vec3(0.0f, 0.0f, -1.0f), 520.0f).setRange(100.0f);
	update();
	render();
	expectNear(middle(), all, all.x * 0.003f);
}

TEST_F(D3D12Lighting, ALightThatDoesNotReachAnObjectTakesNoPlace)
{
	makeCamera();
	makeWall({ kWhite, 0.0f, 1.0f });
	makePoint(Vec3(0.0f, 0.0f, -1.0f), 10.0f);
	update();
	render();
	const Vec3 alone = middle();
	EXPECT_GT(alone.x, 0.05f);
	for (int i = 0; i < 10; ++i) {
		// Spots much stronger that turn their back, and points whose range is too short.
		makeLight(LightType::Spot, Vec3(0.0f, 0.0f, -1.0f), -Vec3::UNIT_Z, 100000.0f);
		makePoint(Vec3(0.0f, 0.0f, -1.0f), 100000.0f).setRange(0.5f);
	}
	update();
	render();
	expectNear(middle(), alone, 0.001f);
}

TEST_F(D3D12Lighting, EachObjectHasItsOwnLights)
{
	// Two cubes far apart, each with 8 lights of its colour close to it: more than 8 in the image.
	makeCamera(Vec3(0.0f, 0.0f, -8.0f));
	const MaterialHandle white = renderer->createStandardMaterial();
	const MeshHandle cube = renderer->createMesh(lattice::renderer::makeCube(2.0f), "Cube");
	for (const float side : { -1.0f, 1.0f }) {
		Node& node = scene->createNode("cube");
		node.addComponent<Transform>(Vec3(4.0f * side, 0.0f, 0.0f));
		node.addComponent<MeshRenderer>(cube, white);
		for (int i = 0; i < 8; ++i) {
			Light& light = makePoint(Vec3(4.0f * side, 0.0f, -2.0f), 100.0f);
			light.setRange(20.0f);	// it reaches the other cube, with less light
			light.setColor(side < 0.0f ? kRed : Vec3(0.0f, 0.0f, 1.0f));
		}
	}
	update();
	render(64, 64);
	EXPECT_EQ(renderer->stats().localLights, 16u);
	const Vec3 left = at(32 - 18, 32);
	const Vec3 right = at(32 + 18, 32);
	EXPECT_GT(left.x, 1.0f);
	EXPECT_EQ(left.z, 0.0f);
	EXPECT_GT(right.z, 1.0f);
	EXPECT_EQ(right.x, 0.0f);
}

TEST_F(D3D12Lighting, LightsOutOfViewAreIgnoredAndMovedOnesFollowed)
{
	makeCamera();
	makeWall({ kWhite, 0.0f, 1.0f });
	Light& light = makePoint(Vec3(0.0f, 0.0f, -50.0f), 100.0f);	// far behind the camera
	update();
	render();
	EXPECT_EQ(renderer->stats().localLights, 0u);
	expectNear(middle(), kBlack);
	light.node().transform()->setPosition(Vec3(0.0f, 0.0f, -4.0f));	// still behind, but its range reaches the wall
	update();
	render();
	EXPECT_EQ(renderer->stats().localLights, 1u);
	EXPECT_GT(middle().x, 0.05f);
	light.node().setActive(false);
	render();
	EXPECT_EQ(renderer->stats().localLights, 0u);
	expectNear(middle(), kBlack);
}

// --- Normal maps ---

TEST_F(D3D12Lighting, AFlatNormalMapChangesNothing)
{
	// On a sphere: the normal and the direction of the image are different at each pixel.
	makeCamera();
	const MaterialHandle material = renderer->createStandardMaterial();
	setLook(material, { Vec3(0.8f, 0.4f, 0.1f), 0.3f, 0.3f });
	Node& node = scene->createNode("sphere");
	node.addComponent<MeshRenderer>(renderer->createMesh(lattice::renderer::makeSphere(1.0f), "Sphere"), material);
	makeLight(Vec3(0.5f, -0.5f, 1.0f), 5.0f);
	update();
	render(64, 64);
	const ReadbackData without = image;
	renderer->material(material)->setTexture("normalMap", flatImage(128, 128, 255));
	render(64, 64);
	int lit = 0;
	for (std::uint32_t y = 0; y < 64; ++y)
		for (std::uint32_t x = 0; x < 64; ++x) {
			const Vec3 expected = pixelAt(without, x, y).xyz();
			SCOPED_TRACE(testing::Message() << "pixel " << x << ", " << y);
			expectNear(at(x, y), expected, 0.0001f + expected.x * 0.002f);
			lit += expected.x > 0.1f;
		}
	EXPECT_GT(lit, 500);
	renderer->material(material)->setTexture("normalMap", {});	// none again
	render(64, 64);
	EXPECT_EQ(image.pixels, without.pixels);
}

TEST_F(D3D12Lighting, RedLeansTheNormalToTheRightAndGreenToTheTop)
{
	makeCamera();
	const Look look{ Vec3(0.8f, 0.4f, 0.1f), 0.2f, 0.5f };
	const MaterialHandle wall = makeWall(look);
	const Light& light = makeLight(Vec3(-0.3f, -0.4f, 1.0f), 5.0f);
	const Vec3 toLight = -light.direction();
	update();
	const float lean = 64.0f / 127.0f;	// 128 + 64
	const float blue = 110.0f / 127.0f;	// 128 + 110
	for (const auto& [red, green, normal] : {
			std::tuple{ 192, 128, Vec3(lean, 0.0f, -blue) }, std::tuple{ 64, 128, Vec3(-lean, 0.0f, -blue) },
			std::tuple{ 128, 192, Vec3(0.0f, lean, -blue) }, std::tuple{ 128, 64, Vec3(0.0f, -lean, -blue) } }) {
		renderer->material(wall)->setTexture("normalMap", flatImage(static_cast<std::uint8_t>(red), static_cast<std::uint8_t>(green), 238));
		render();
		SCOPED_TRACE(testing::Message() << "red " << red << ", green " << green);
		expectNormal(look, normal.normalisedCopy(), toLight, 5.0f);
	}
}

TEST_F(D3D12Lighting, TheReliefTurnsWithTheObject)
{
	makeCamera();
	const Look look{ kWhite, 0.0f, 0.6f };
	const MaterialHandle wall = makeWall(look);
	Transform& transform = *scene->root().findChild("wall")->transform();
	// A quarter turn on the screen, against the clock: the right of the image is now at the top.
	transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Z, kPi / 2.0f) * transform.rotation());
	transform.setScale(Vec3(3.0f, 1.0f, 0.5f));	// and stretched: the relief keeps its slope
	const Vec3 right = transform.worldMatrix().transformDirection(Vec3::UNIT_X).normalisedCopy();
	EXPECT_NEAR(std::abs(right.y), 1.0f, 1e-5f);
	renderer->material(wall)->setTexture("normalMap", flatImage(192, 128, 238));
	const Light& light = makeLight(Vec3(-0.3f, -0.4f, 1.0f), 5.0f);
	update();
	render();
	expectNormal(look, (right * 64.0f + kWallNormal * 110.0f).normalisedCopy(), -light.direction(), 5.0f);
}

TEST_F(D3D12Lighting, TheReliefFollowsAMirroredOrTiledImage)
{
	makeCamera();
	const Look look{ kWhite, 0.0f, 0.6f };
	const Light& light = makeLight(Vec3(-0.3f, -0.4f, 1.0f), 5.0f);
	const MaterialHandle material = renderer->createStandardMaterial();
	setLook(material, look);
	renderer->material(material)->setTexture("normalMap", flatImage(192, 160, 238));
	// A wall that faces the camera, whose image goes from right to left, 4 times.
	lattice::renderer::MeshData data;
	data.vertices = {
		{ Vec3(-9.0f, 9.0f, 0.0f), kWallNormal, { 4.0f, 0.0f } }, { Vec3(9.0f, 9.0f, 0.0f), kWallNormal, { 0.0f, 0.0f } },
		{ Vec3(9.0f, -9.0f, 0.0f), kWallNormal, { 0.0f, 1.0f } }, { Vec3(-9.0f, -9.0f, 0.0f), kWallNormal, { 4.0f, 1.0f } } };
	data.indices = { 0, 1, 2, 0, 2, 3 };
	MeshRenderer& object = scene->createNode("wall").addComponent<MeshRenderer>(renderer->createMesh(data, "Mirrored"), material);
	update();
	render();
	expectNormal(look, Vec3(-64.0f, 32.0f, -110.0f).normalisedCopy(), -light.direction(), 5.0f);

	// Without coordinates, there is no right nor top: the map is ignored.
	for (lattice::renderer::Vertex& vertex : data.vertices)
		vertex.uv = { 0.0f, 0.0f };
	object.setMesh(renderer->createMesh(data, "No coordinates"));
	render();
	expectNormal(look, kWallNormal, -light.direction(), 5.0f);
}

// --- Interpolation ---

TEST_F(D3D12Lighting, AnInterpolatedLightShinesFromBetweenItsSteps)
{
	makeCamera();
	makeWall({ kWhite, 0.0f, 1.0f });
	for (const LightType type : { LightType::Directional, LightType::Point, LightType::Spot }) {
		Light& light = makeLight(type, Vec3(-20.0f, 0.0f, -1.0f), Vec3::UNIT_Z, 10.0f);
		Transform& transform = *light.node().transform();
		transform.setInterpolated(true);
		transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, -0.8f * kPi));	// away from the wall
		scene->fixedUpdate(0.02f);
		transform.setPosition(Vec3(20.0f, 0.0f, -1.0f));
		transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, 0.8f * kPi));
		update();
		SCOPED_TRACE(testing::Message() << "type " << static_cast<int>(type));
		alpha = 1.0f;
		render();
		expectNear(middle(), kBlack);
		// Halfway, through the back: turned away, but at x = 0. Only the point light reaches the wall.
		alpha = 0.5f;
		render();
		if (type == LightType::Point)
			EXPECT_GT(middle().x, 0.1f);
		else
			expectNear(middle(), kBlack);

		// Then straight at the wall halfway: the short way is now through the front.
		transform.resetInterpolation();
		transform.setPosition(Vec3(-20.0f, 0.0f, -1.0f));
		transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, -0.49f * kPi));
		scene->fixedUpdate(0.02f);
		transform.setPosition(Vec3(20.0f, 0.0f, -1.0f));
		transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, 0.49f * kPi));
		update();
		render();
		const float halfway = middle().x;
		transform.resetInterpolation();
		transform.setPosition(Vec3(0.0f, 0.0f, -1.0f));
		transform.setRotation(Quat::IDENTITY);
		update();
		render();
		EXPECT_GT(halfway, 0.1f);
		EXPECT_NEAR(halfway, middle().x, 0.002f);
		scene->destroy(light.node());
		update();
	}
}
