#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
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
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"
#include "Renderer/Camera.h"
#include "Renderer/Light.h"
#include "Renderer/MeshRenderer.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"
#include "Renderer/Temporal.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0023: the depth and motion pass, the temporal anti-aliasing, the render scale and the sharpness. The
// tests of drawing are skipped on a machine without Direct3D 12.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Quat;
	using lattice::math::Vec2;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::AntiAliasing;
	using lattice::renderer::Camera;
	using lattice::renderer::MaterialHandle;
	using lattice::renderer::MeshHandle;
	using lattice::renderer::MeshRenderer;
	using lattice::renderer::Renderer;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::TextureUsage;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	constexpr std::uint32_t kSize = 32;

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

	// The value of a 16-bit float; no infinity, no NaN.
	float fromHalf(std::uint16_t half)
	{
		const int exponent = (half >> 10) & 0x1F;
		const float mantissa = static_cast<float>(half & 0x3FF) / 1024.0f;
		const float value = exponent == 0 ? std::ldexp(mantissa, -14) : std::ldexp(1.0f + mantissa, exponent - 15);
		return (half & 0x8000) != 0 ? -value : value;
	}

	// One number per pixel, such as the red of an image.
	struct Plane {
		std::uint32_t width = 0;
		std::uint32_t height = 0;
		std::vector<float> values;

		[[nodiscard]] float at(std::uint32_t x, std::uint32_t y) const { return values[static_cast<std::size_t>(y) * width + x]; }
	};

	// The channel of an image of 16-bit floats.
	Plane channel(const ReadbackData& data, std::size_t channels, std::size_t index)
	{
		Plane plane{ data.width, data.height, {} };
		for (std::size_t i = 0; i < static_cast<std::size_t>(data.width) * data.height; ++i) {
			std::uint16_t half;
			std::memcpy(&half, data.pixels.data() + (i * channels + index) * 2, sizeof(half));
			plane.values.push_back(fromHalf(half));
		}
		return plane;
	}

	// The average difference between two images of the same size.
	float difference(const Plane& a, const Plane& b)
	{
		EXPECT_EQ(a.values.size(), b.values.size());
		float sum = 0.0f;
		for (std::size_t i = 0; i < std::min(a.values.size(), b.values.size()); ++i)
			sum += std::abs(a.values[i] - b.values[i]);
		return sum / static_cast<float>(a.values.size());
	}

	// The largest one.
	float largestDifference(const Plane& a, const Plane& b)
	{
		EXPECT_EQ(a.values.size(), b.values.size());
		float largest = 0.0f;
		for (std::size_t i = 0; i < std::min(a.values.size(), b.values.size()); ++i)
			largest = std::max(largest, std::abs(a.values[i] - b.values[i]));
		return largest;
	}

	// The curve of LatticeToneMapping.ps.hlsl.
	float toneMapped(float x)
	{
		return std::min((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 1.0f);
	}

	// A camera 2 metres in front of the origin, looking at it, in an image of 32 x 32 pixels, with a field of
	// view of 90 degrees: at a distance d, the image is 2 d metres wide. The background is black, and the
	// objects give out their own light.
	class D3D12Temporal : public ::testing::Test {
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
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);
			renderer = std::make_unique<Renderer>(*device, lattice::renderer::RendererDesc{ Format::RGBA16Float, Format::D32Float });
			scene = std::make_unique<Scene>();
			scene->addSystem(*renderer);
			// Missing in Release: the messages are then not checked.
			if (SUCCEEDED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&_messages))))
				_messages->ClearStoredMessages();

			cameraNode = &scene->createNode("camera");
			cameraNode->addComponent<Transform>(Vec3(0.0f, 0.0f, -2.0f));
			camera = &cameraNode->addComponent<Camera>();
			camera->setFieldOfView(std::numbers::pi_v<float> / 2.0f);
			camera->setExposure(-std::log2(1.2f));	// light is multiplied by 1
			camera->setSharpness(0.0f);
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

		// A cube that gives out white light, in cd/m2.
		Node& makeLamp(const Vec3& position, float light = 1.0f, float side = 1.0f)
		{
			const MaterialHandle material = renderer->createStandardMaterial("Lamp");
			renderer->material(material)->set("baseColor", Vec4(0.0f, 0.0f, 0.0f, 1.0f));
			renderer->material(material)->set("emissive", Vec3(light, light, light));
			if (_cube.isNull())
				_cube = renderer->createMesh(lattice::renderer::makeCube(), "Cube");
			Node& node = scene->createNode("lamp");
			node.addComponent<Transform>(position).setScale(Vec3(side, side, side));
			node.addComponent<MeshRenderer>(_cube, material);
			return node;
		}

		// Two lamps whose edges cross the pixels at an angle.
		void makeSlantedScene()
		{
			makeLamp(Vec3(0.1f, 0.05f, 0.0f)).transform()->setRotation(Quat::fromEuler(0.0f, 0.0f, 0.35f));
			makeLamp(Vec3(-0.9f, 0.7f, 0.5f), 0.4f, 0.6f).transform()->setRotation(Quat::fromEuler(0.3f, 0.5f, 0.2f));
		}

		// Draws one image. screen is what is shown, motion and sceneRed are those of the scene.
		void render(std::uint32_t size = kSize)
		{
			scene->update(0.02f);
			renderer->updateBoxes(*scene);
			lattice::rhi::TextureDesc desc;
			desc.usage = TextureUsage::RenderTarget;
			desc.format = Format::RGBA16Float;
			desc.width = size;
			desc.height = size;
			const TextureHandle target = device->createTexture(desc);
			desc.usage = TextureUsage::DepthTarget;
			desc.format = Format::D32Float;
			const TextureHandle depth = device->createTexture(desc);

			const auto keep = [this](TextureHandle texture) {
				list->barrier(texture, ResourceState::RenderTarget, ResourceState::CopySource);
				const ReadbackHandle readback = list->readTexture(texture);
				list->barrier(texture, ResourceState::CopySource, ResourceState::RenderTarget);
				return readback;
			};
			device->beginFrame();
			list->begin();
			renderer->render(*list, { target, depth, size, size });
			if (onTop)
				onTop(target, depth);
			const std::array readbacks{ keep(target), keep(renderer->sceneTexture()), keep(renderer->motionTexture()) };
			list->end();
			device->submit(*list);
			device->endFrame();
			device->waitIdle();
			device->destroy(target);
			device->destroy(depth);

			const std::optional<ReadbackData> shown = device->takeReadback(readbacks[0]);
			const std::optional<ReadbackData> drawn = device->takeReadback(readbacks[1]);
			const std::optional<ReadbackData> moved = device->takeReadback(readbacks[2]);
			ASSERT_TRUE(shown && drawn && moved);
			screen = channel(*shown, 4, 0);
			sceneRed = channel(*drawn, 4, 0);
			motionX = channel(*moved, 2, 0);
			motionY = channel(*moved, 2, 1);
		}

		void render(std::uint32_t size, int count)
		{
			for (int i = 0; i < count; ++i)
				render(size);
		}

		// One image without anti-aliasing.
		Plane plain(std::uint32_t size = kSize)
		{
			const AntiAliasing before = camera->antiAliasing();
			camera->setAntiAliasing(AntiAliasing::None);
			render(size);
			camera->setAntiAliasing(before);
			return screen;
		}

		// What the anti-aliasing should give: each pixel is the average of the 16 x 16 samples in it and of those
		// around, made as in LatticeTemporal.cs.hlsl: with the same filter, and a bright colour counts less.
		Plane reference()
		{
			constexpr std::uint32_t kSamples = 16;
			const AntiAliasing before = camera->antiAliasing();
			camera->setAntiAliasing(AntiAliasing::None);
			render(kSize * kSamples);
			camera->setAntiAliasing(before);
			Plane result{ kSize, kSize, {} };
			for (std::uint32_t y = 0; y < kSize; ++y) {
				for (std::uint32_t x = 0; x < kSize; ++x) {
					float sum = 0.0f;
					float weights = 0.0f;
					const std::uint32_t firstX = x > 0 ? (x - 1) * kSamples : 0;
					const std::uint32_t firstY = y > 0 ? (y - 1) * kSamples : 0;
					for (std::uint32_t j = firstY; j < std::min((y + 2) * kSamples, sceneRed.height); ++j) {
						for (std::uint32_t i = firstX; i < std::min((x + 2) * kSamples, sceneRed.width); ++i) {
							const float awayX = (static_cast<float>(i) + 0.5f) / kSamples - (static_cast<float>(x) + 0.5f);
							const float awayY = (static_cast<float>(j) + 0.5f) / kSamples - (static_cast<float>(y) + 0.5f);
							const float weight = std::exp(-2.29f * (awayX * awayX + awayY * awayY));
							const float value = sceneRed.at(i, j);
							sum += weight * value / (1.0f + value);
							weights += weight;
						}
					}
					const float mean = sum / weights;
					result.values.push_back(toneMapped(mean / (1.0f - mean)));
				}
			}
			return result;
		}

		std::vector<std::string> errors;
		std::function<void(TextureHandle, TextureHandle)> onTop;	// draws after the scene, given the target and its depth
		Plane screen;
		Plane sceneRed;
		Plane motionX;
		Plane motionY;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
		std::unique_ptr<Renderer> renderer;
		std::unique_ptr<Scene> scene;
		Node* cameraNode = nullptr;
		Camera* camera = nullptr;
	private:
		MeshHandle _cube;
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel{ Level::Info };
	};
}

// --- The calculations made on the CPU ---

TEST(RendererTemporal, TheSceneIsScaledAndNeverEmpty)
{
	EXPECT_EQ(lattice::renderer::scaledSize(1920, 1.0f), 1920u);
	EXPECT_EQ(lattice::renderer::scaledSize(1920, 0.5f), 960u);
	EXPECT_EQ(lattice::renderer::scaledSize(1080, 0.67f), 724u);
	EXPECT_EQ(lattice::renderer::scaledSize(1, 0.5f), 1u);
}

TEST(RendererTemporal, ASmallerSceneNeedsMorePlaces)
{
	EXPECT_EQ(lattice::renderer::jitterCount(1.0f), 8u);
	EXPECT_EQ(lattice::renderer::jitterCount(0.67f), 18u);
	EXPECT_EQ(lattice::renderer::jitterCount(0.5f), 32u);
}

TEST(RendererTemporal, TheJitterCoversThePixelEvenly)
{
	for (const std::uint32_t count : { 8u, 18u, 32u }) {
		Vec2 sum(0.0f, 0.0f);
		std::array<bool, 4> quarters{};
		for (std::uint32_t i = 0; i < count; ++i) {
			const Vec2 place = lattice::renderer::jitterAt(i);
			EXPECT_LE(std::abs(place.x), 0.5f);
			EXPECT_LE(std::abs(place.y), 0.5f);
			sum += place;
			quarters[(place.x < 0.0f ? 0 : 1) + (place.y < 0.0f ? 0 : 2)] = true;
		}
		// Otherwise the whole image would be shifted.
		EXPECT_LT(std::abs(sum.x) / static_cast<float>(count), 0.07f) << count;
		EXPECT_LT(std::abs(sum.y) / static_cast<float>(count), 0.07f) << count;
		EXPECT_TRUE(quarters[0] && quarters[1] && quarters[2] && quarters[3]) << count;
	}
}

TEST(RendererTemporal, TheBiasOfTheMipmaps)
{
	EXPECT_EQ(lattice::renderer::mipBiasFor(1.0f), 0.0f);
	EXPECT_EQ(lattice::renderer::mipBiasFor(0.67f), -0.5f);
	EXPECT_EQ(lattice::renderer::mipBiasFor(0.5f), -1.0f);
}

// --- The motion ---

TEST_F(D3D12Temporal, NothingMovesInAStillScene)
{
	makeSlantedScene();
	render(kSize, 3);	// the jitter must not count as a motion
	EXPECT_LT(largestDifference(motionX, Plane{ kSize, kSize, std::vector<float>(kSize * kSize) }), 1e-5f);
	EXPECT_LT(largestDifference(motionY, Plane{ kSize, kSize, std::vector<float>(kSize * kSize) }), 1e-5f);
}

TEST_F(D3D12Temporal, AnObjectThatMoves)
{
	Node& lamp = makeLamp(Vec3(0.0f, 0.0f, 0.0f));
	render();
	// Its front face is at 1.5 metres: the image is 3 metres wide there.
	lamp.transform()->setPosition(Vec3(0.3f, 0.15f, 0.0f));
	render();
	EXPECT_NEAR(motionX.at(17, 15), -0.1f, 1e-3f);	// it was more to the left
	EXPECT_NEAR(motionY.at(17, 15), 0.05f, 1e-3f);	// and lower: y goes down
	EXPECT_EQ(motionX.at(1, 1), 0.0f);				// the background
	render();
	EXPECT_NEAR(motionX.at(17, 15), 0.0f, 1e-5f);	// it has stopped
}

TEST_F(D3D12Temporal, AMaskedObjectThatMoves)
{
	Node& lamp = makeLamp(Vec3(0.0f, 0.0f, 0.0f));
	const auto look = renderer->createStandardMaterial(lattice::renderer::MaterialDesc{ .name = "Mask", .masked = true });
	lamp.getComponent<MeshRenderer>()->setMaterial(look);
	render();
	lamp.transform()->setPosition(Vec3(0.3f, 0.15f, 0.0f));
	render();
	EXPECT_NEAR(motionX.at(17, 15), -0.1f, 1e-3f);
	EXPECT_NEAR(motionY.at(17, 15), 0.05f, 1e-3f);
	render();
	EXPECT_NEAR(motionX.at(17, 15), 0.0f, 1e-5f);
	// All of it is a hole: only the background, which does not move.
	renderer->material(look)->setAlphaCutoff(2.0f);
	lamp.transform()->setPosition(Vec3(0.0f, 0.0f, 0.0f));
	render();
	EXPECT_EQ(motionX.at(17, 15), 0.0f);
}

TEST_F(D3D12Temporal, ACameraThatMoves)
{
	makeLamp(Vec3(0.0f, 0.0f, 0.0f));
	render();
	cameraNode->transform()->setPosition(Vec3(0.3f, 0.0f, -2.0f));
	render();
	EXPECT_NEAR(motionX.at(14, 16), 0.1f, 1e-3f);
	EXPECT_NEAR(motionY.at(14, 16), 0.0f, 1e-5f);
}

TEST_F(D3D12Temporal, AnObjectThatComesBackCountsAsStill)
{
	Node& lamp = makeLamp(Vec3(0.0f, 0.0f, 0.0f));
	render();
	lamp.setActive(false);
	render();
	lamp.setActive(true);
	lamp.transform()->setPosition(Vec3(0.3f, 0.0f, 0.0f));
	render();
	EXPECT_NEAR(motionX.at(17, 16), 0.0f, 1e-5f);
}

TEST_F(D3D12Temporal, NothingMovesAcrossACut)
{
	makeLamp(Vec3(0.0f, 0.0f, 0.0f));
	render();
	cameraNode->transform()->setPosition(Vec3(0.3f, 0.0f, -2.0f));
	camera->resetHistory();
	render();
	EXPECT_NEAR(motionX.at(14, 16), 0.0f, 1e-5f);
}

// --- The images blended together ---

TEST_F(D3D12Temporal, AStillImageBecomesTheAverageOfManySamples)
{
	makeSlantedScene();
	const Plane wanted = reference();
	const float jagged = difference(plain(), wanted);
	render(kSize, 48);
	EXPECT_LT(difference(screen, wanted), jagged * 0.25f) << "without anti-aliasing: " << jagged;
}

TEST_F(D3D12Temporal, AStillImageStaysStill)
{
	makeSlantedScene();
	render(kSize, 48);
	Plane before = screen;
	for (int i = 0; i < 8; ++i) {
		render();
		EXPECT_LT(largestDifference(before, screen), 0.08f);
		before = screen;
	}
}

TEST_F(D3D12Temporal, WithoutItEachImageIsTheSame)
{
	makeSlantedScene();
	const Plane first = plain();
	render(kSize, 3);
	EXPECT_EQ(plain().values, first.values);
	EXPECT_EQ(plain().values, first.values);
	// One sample: a pixel is lit or it is not.
	const float bright = toneMapped(1.0f);
	const float dim = toneMapped(0.4f);
	for (const float value : first.values)
		EXPECT_TRUE(value == 0.0f || std::abs(value - bright) < 0.01f || std::abs(value - dim) < 0.01f) << value;
}

TEST_F(D3D12Temporal, AnObjectLeavesNoTrail)
{
	Node& lamp = makeLamp(Vec3(-1.0f, 0.0f, 0.0f));
	render(kSize, 16);
	for (int i = 1; i <= 10; ++i) {	// about two pixels per image
		lamp.transform()->setPosition(Vec3(-1.0f + 0.2f * static_cast<float>(i), 0.0f, 0.0f));
		render();
	}
	// It goes from x = 1 to 2 metres at 1.5 metres: from about pixel 21. The place it left is black again.
	for (std::uint32_t x = 0; x < 18; ++x)
		EXPECT_LT(screen.at(x, 16), 0.01f) << x;
	EXPECT_NEAR(screen.at(25, 16), toneMapped(1.0f), 0.02f);
}

TEST_F(D3D12Temporal, TheEdgesOfWhatMovesAreSmoothToo)
{
	Node& lamp = makeLamp(Vec3(-0.5f, 0.0f, 0.0f));
	lamp.transform()->setRotation(Quat::fromEuler(0.0f, 0.0f, 0.35f));
	for (int i = 0; i < 20; ++i) {
		lamp.transform()->setPosition(Vec3(-0.5f + 0.03f * static_cast<float>(i), 0.0f, 0.0f));
		render();
	}
	const Plane moving = screen;
	const Plane wanted = reference();
	const float jagged = difference(plain(), wanted);
	EXPECT_LT(difference(moving, wanted), jagged) << "without anti-aliasing: " << jagged;
}

TEST_F(D3D12Temporal, AfterAResetThePreviousImagesAreForgotten)
{
	makeSlantedScene();
	render();
	const Plane first = screen;
	render(kSize, 5);
	EXPECT_GT(largestDifference(screen, first), 0.05f);
	camera->resetHistory();
	render();
	EXPECT_LT(largestDifference(screen, first), 1e-3f);
}

TEST_F(D3D12Temporal, AnotherSizeForgetsThemAsWell)
{
	makeSlantedScene();
	render();
	const Plane first = screen;
	render(kSize, 3);
	render(kSize * 2);
	render(kSize);
	EXPECT_LT(largestDifference(screen, first), 1e-3f);
}

TEST_F(D3D12Temporal, AnotherExposureIsNotATrail)
{
	makeSlantedScene();
	render(kSize, 48);
	camera->setExposure(camera->exposure() + 1.0f);	// half as bright
	render();
	const Plane atOnce = screen;
	render(kSize, 48);
	// No more than what the jitter moves in a still image.
	EXPECT_LT(largestDifference(atOnce, screen), 0.08f);
}

TEST_F(D3D12Temporal, AVeryBrightPixelStaysFinite)
{
	makeLamp(Vec3(0.1f, 0.0f, 0.0f), 1.0e9f, 0.7f);
	render(kSize, 12);
	for (const float value : screen.values) {
		EXPECT_GE(value, 0.0f);
		EXPECT_LE(value, 1.0f);
	}
	EXPECT_NEAR(screen.at(16, 16), 1.0f, 1e-3f);
}

// --- A scene smaller than the window ---

TEST_F(D3D12Temporal, TheSceneHasItsOwnSize)
{
	makeSlantedScene();
	camera->setRenderScale(0.5f);
	render();
	EXPECT_EQ(sceneRed.width, kSize / 2);
	EXPECT_EQ(motionX.width, kSize / 2);
	EXPECT_EQ(screen.width, kSize);
	camera->setAntiAliasing(AntiAliasing::None);	// the scale is not used
	render();
	EXPECT_EQ(sceneRed.width, kSize);
}

TEST_F(D3D12Temporal, TheDetailsAreFoundAgain)
{
	makeSlantedScene();
	const Plane wanted = reference();

	// The same number of pixels, enlarged by a linear filter.
	const Plane quarter = plain(kSize / 2);
	Plane enlarged{ kSize, kSize, {} };
	for (std::uint32_t y = 0; y < kSize; ++y) {
		for (std::uint32_t x = 0; x < kSize; ++x) {
			const float px = std::clamp((static_cast<float>(x) + 0.5f) / 2.0f - 0.5f, 0.0f, static_cast<float>(quarter.width - 1));
			const float py = std::clamp((static_cast<float>(y) + 0.5f) / 2.0f - 0.5f, 0.0f, static_cast<float>(quarter.height - 1));
			const auto x0 = static_cast<std::uint32_t>(px);
			const auto y0 = static_cast<std::uint32_t>(py);
			const std::uint32_t x1 = std::min(x0 + 1, quarter.width - 1);
			const std::uint32_t y1 = std::min(y0 + 1, quarter.height - 1);
			const float fx = px - static_cast<float>(x0);
			const float fy = py - static_cast<float>(y0);
			enlarged.values.push_back((quarter.at(x0, y0) * (1.0f - fx) + quarter.at(x1, y0) * fx) * (1.0f - fy)
				+ (quarter.at(x0, y1) * (1.0f - fx) + quarter.at(x1, y1) * fx) * fy);
		}
	}

	const float simple = difference(enlarged, wanted);
	for (const float scale : { 0.5f, 0.67f }) {
		camera->setRenderScale(scale);
		camera->resetHistory();
		render(kSize, 96);
		EXPECT_LT(difference(screen, wanted), simple * 0.2f) << scale << ", simply enlarged: " << simple;
	}
}

TEST_F(D3D12Temporal, AMovingReflectionShowsNoGrid)
{
	// A reflection does not stay on its surface: the history is always a little late there, and is brought back to
	// the colours of the scene, whose pixels are larger.
	const MaterialHandle gold = renderer->createStandardMaterial("Gold");
	renderer->material(gold)->set("metallic", 1.0f);
	renderer->material(gold)->set("roughness", 0.4f);
	Node& sphere = scene->createNode("sphere");
	sphere.addComponent<Transform>(Vec3(0.0f, 0.0f, 0.0f));
	sphere.addComponent<MeshRenderer>(renderer->createMesh(lattice::renderer::makeSphere(1.0f, 64, 32), "Sphere"), gold);
	Node& sun = scene->createNode("sun");
	sun.addComponent<Transform>(Vec3(0.0f, 0.0f, 0.0f), Quat::fromEuler(0.3f, 0.3f, 0.0f));
	sun.addComponent<lattice::renderer::Light>(lattice::renderer::LightType::Directional).setIntensity(3.0f);

	// How much a pixel differs from its neighbours, around the brightest one: the reflection is smooth there.
	constexpr std::uint32_t kLarge = 256;
	const auto grid = [this] {
		const std::size_t brightest = static_cast<std::size_t>(std::max_element(screen.values.begin(), screen.values.end()) - screen.values.begin());
		const auto middleX = static_cast<std::uint32_t>(std::clamp<std::size_t>(brightest % kLarge, 40, kLarge - 40));
		const auto middleY = static_cast<std::uint32_t>(std::clamp<std::size_t>(brightest / kLarge, 40, kLarge - 40));
		float sum = 0.0f;
		for (std::uint32_t y = middleY - 35; y < middleY + 35; ++y)
			for (std::uint32_t x = middleX - 35; x < middleX + 35; ++x)
				sum += std::abs(screen.at(x, y) - (screen.at(x - 1, y) + screen.at(x + 1, y) + screen.at(x, y - 1) + screen.at(x, y + 1)) / 4.0f);
		return sum / (70.0f * 70.0f);
	};

	camera->setSharpness(0.3f);	// the default one: it makes a grid easier to see
	for (const float scale : { 1.0f, 0.67f, 0.5f }) {
		camera->setRenderScale(scale);
		camera->resetHistory();
		// Around the sphere, always looking at it.
		for (int i = 0; i < 40; ++i) {
			const float angle = -0.2f + 0.004f * static_cast<float>(i);
			cameraNode->transform()->setRotation(Quat::fromEuler(0.0f, angle, 0.0f));
			cameraNode->transform()->setPosition(Vec3(-std::sin(angle), 0.0f, -std::cos(angle)) * 2.0f);
			render(kLarge);
		}
		EXPECT_LT(grid(), 0.003f) << scale;
	}
}

TEST_F(D3D12Temporal, TheSceneHidesWhatIsDrawnOnTopAtEveryScale)
{
	makeLamp(Vec3(0.0f, 0.0f, 0.0f));
	const auto shader = lattice::rhi::loadShader(device->backend(), "CopyDepth", lattice::rhi::ShaderStage::Compute);
	ASSERT_TRUE(shader.has_value());
	const lattice::rhi::ComputePipelineHandle copy = device->createComputePipeline({ &*shader, "CopyDepth" });
	lattice::rhi::TextureDesc desc;
	desc.usage = TextureUsage::Storage;
	desc.format = Format::R32Float;
	desc.width = kSize;
	desc.height = kSize;
	const TextureHandle result = device->createTexture(desc);

	for (const float scale : { 1.0f, 0.67f, 0.5f }) {
		camera->setRenderScale(scale);
		ReadbackHandle readback;
		onTop = [&](TextureHandle, TextureHandle depth) {
			list->barrier(depth, ResourceState::DepthWrite, ResourceState::ShaderRead);
			list->barrier(result, ResourceState::ShaderRead, ResourceState::ShaderWrite);
			list->setComputePipeline(copy);
			list->setTexture(0, depth);
			list->setStorageTexture(0, result);
			list->dispatch(kSize / 8, kSize / 8);
			list->barrier(result, ResourceState::ShaderWrite, ResourceState::CopySource);
			readback = list->readTexture(result);
			list->barrier(result, ResourceState::CopySource, ResourceState::ShaderRead);
			list->barrier(depth, ResourceState::ShaderRead, ResourceState::DepthWrite);
		};
		render();
		const std::optional<ReadbackData> data = device->takeReadback(readback);
		ASSERT_TRUE(data.has_value());
		const auto depthAt = [&](std::size_t x, std::size_t y) {
			float value;
			std::memcpy(&value, data->pixels.data() + (y * kSize + x) * 4, sizeof(value));
			return value;
		};
		// The front face, 1.5 metres away.
		const Vec4 clip = camera->projectionMatrix(1.0f) * Vec4(0.0f, 0.0f, 1.5f, 1.0f);
		for (const std::size_t place : { std::size_t{ 13 }, std::size_t{ 16 }, std::size_t{ 19 } })
			EXPECT_NEAR(depthAt(place, place), clip.z / clip.w, 1e-5f) << scale;
		EXPECT_EQ(depthAt(1, 1), 0.0f) << scale;
		EXPECT_EQ(depthAt(30, 30), 0.0f) << scale;
	}
	onTop = nullptr;
	device->destroy(result);
	device->destroy(copy);
}

TEST_F(D3D12Temporal, ASmallerSceneReadsTheSameMipmaps)
{
	// Each level has its own grey.
	std::vector<std::vector<std::uint8_t>> pixels;
	std::vector<lattice::rhi::TextureLevel> levels;
	constexpr std::array<std::uint8_t, 4> kGreys{ 40, 90, 150, 220 };
	for (std::uint32_t level = 0; level < 4; ++level) {
		const std::size_t side = static_cast<std::size_t>(kSize * 2) >> level;
		pixels.emplace_back(side * side * 4, kGreys[level]);
		levels.push_back({ pixels.back().data() });
	}
	lattice::rhi::TextureDesc desc;
	desc.usage = TextureUsage::Sampled;
	desc.format = Format::RGBA8Unorm;
	desc.width = kSize * 2;
	desc.height = kSize * 2;
	desc.levels = levels;
	const TextureHandle texture = device->createTexture(desc);

	// A square of 4 metres, 2 metres away: two pixels of the texture for each one of the window.
	const MaterialHandle material = renderer->createStandardMaterial("Levels");
	renderer->material(material)->setTexture("baseColorMap", texture);
	Node& node = scene->createNode("plane");
	node.addComponent<Transform>(Vec3(0.0f, 0.0f, 0.0f), Quat::fromAxisAngle(Vec3::UNIT_X, -std::numbers::pi_v<float> / 2.0f));
	node.addComponent<MeshRenderer>(renderer->createMesh(lattice::renderer::makePlane(4.0f, 4.0f), "Plane"), material);
	constexpr float pi = std::numbers::pi_v<float>;
	renderer->setAmbientLight({ Vec3(pi, pi, pi), Vec3(pi, pi, pi) });

	render();
	const float full = sceneRed.at(kSize / 2, kSize / 2);
	EXPECT_NEAR(full, 90.0f / 255.0f, 0.02f);
	camera->setRenderScale(0.5f);
	render();
	EXPECT_NEAR(sceneRed.at(kSize / 4, kSize / 4), full, 0.02f);
	renderer->destroy(material);
	device->destroy(texture);
}

// --- The sharpness ---

TEST_F(D3D12Temporal, TheSharpnessMakesEdgesSteeperWithoutGoingPastTheirColours)
{
	makeSlantedScene();
	const auto steepness = [this] {
		float sum = 0.0f;
		for (std::uint32_t y = 0; y < kSize; ++y)
			for (std::uint32_t x = 0; x + 1 < kSize; ++x) {
				const float step = screen.at(x + 1, y) - screen.at(x, y);
				sum += step * step;
			}
		return sum;
	};
	// The same images each time: only the last step differs.
	std::array<float, 3> steep{};
	constexpr std::array<float, 3> kValues{ 0.0f, 0.3f, 1.0f };
	for (std::size_t i = 0; i < kValues.size(); ++i) {
		camera->setSharpness(kValues[i]);
		camera->resetHistory();
		render(kSize, 24);
		steep[i] = steepness();
		for (const float value : screen.values) {
			EXPECT_GE(value, 0.0f);
			EXPECT_LE(value, toneMapped(1.0f) + 0.005f);
		}
	}
	EXPECT_GT(steep[1], steep[0]);
	EXPECT_GT(steep[2], steep[1]);
}
