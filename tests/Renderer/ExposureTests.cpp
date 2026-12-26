#include <gtest/gtest.h>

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
#include "Math/MathsGeneral.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Format.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"
#include "Renderer/Camera.h"
#include "Renderer/Exposure.h"
#include "Renderer/MeshRenderer.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0022, step 6: the automatic exposure. The calculation runs everywhere; the tests that draw need a GPU
// that runs Direct3D 12, and are skipped without one (CI).

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::approachExposure;
	using lattice::renderer::Camera;
	using lattice::renderer::ExposureMode;
	using lattice::renderer::Histogram;
	using lattice::renderer::HistogramConstants;
	using lattice::renderer::MaterialHandle;
	using lattice::renderer::measureExposure;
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

	// The step of a histogram that starts at ev, a multiple of 0.25; its middle is 0.125 above.
	std::size_t stepAt(float ev) { return static_cast<std::size_t>((ev + 8.0f) * 4.0f); }

	// What a surface must emit, in cd/m2, to be measured at ev.
	float luminanceOf(float ev) { return std::exp2(ev) / 8.0f; }
}

// --- The calculation ---

TEST(Exposure, AnEmptyImageHasNoMeasure)
{
	EXPECT_FALSE(measureExposure(Histogram{}).has_value());
}

TEST(Exposure, AFlatImageIsInTheMiddleOfItsStep)
{
	for (const std::uint32_t count : { 1u, 7u, 8'294'400u }) {	// the last one: 4K
		Histogram histogram{};
		histogram[stepAt(3.0f)] = count;
		EXPECT_FLOAT_EQ(measureExposure(histogram).value(), 3.125f) << count;
	}
	Histogram histogram{};
	histogram.front() = 5;
	EXPECT_FLOAT_EQ(measureExposure(histogram).value(), -7.875f);
	histogram.front() = 0;
	histogram.back() = 5;
	EXPECT_FLOAT_EQ(measureExposure(histogram).value(), 23.875f);
}

TEST(Exposure, TheAverageCountsThePixels)
{
	// 25 % at 2 and 75 % at 10: 15 and 65 parts of the 80 that are left.
	Histogram histogram{};
	histogram[stepAt(2.0f)] = 25;
	histogram[stepAt(10.0f)] = 75;
	EXPECT_NEAR(measureExposure(histogram).value(), (15.0f * 2.125f + 65.0f * 10.125f) / 80.0f, 1e-5f);
}

TEST(Exposure, TheExtremesDoNotCount)
{
	Histogram histogram{};
	histogram[stepAt(-5.0f)] = 10;
	histogram[stepAt(6.0f)] = 80;
	histogram[stepAt(20.0f)] = 10;
	EXPECT_NEAR(measureExposure(histogram).value(), 6.125f, 1e-5f);
}

TEST(Exposure, ManyPixelsAreCountedExactly)
{
	// More than a 32-bit number holds, in all.
	Histogram histogram{};
	histogram[stepAt(0.0f)] = 4'000'000'000u;
	histogram[stepAt(4.0f)] = 4'000'000'000u;
	EXPECT_NEAR(measureExposure(histogram).value(), 2.125f, 1e-5f);
}

TEST(Exposure, ItMovesAtItsSpeedAndStopsAtTheTarget)
{
	EXPECT_FLOAT_EQ(approachExposure(2.0f, 10.0f, 3.0f, 1.0f, 0.5f), 3.5f);
	EXPECT_FLOAT_EQ(approachExposure(10.0f, 2.0f, 3.0f, 1.0f, 0.5f), 9.5f);
	EXPECT_FLOAT_EQ(approachExposure(2.0f, 3.0f, 3.0f, 1.0f, 0.5f), 3.0f);
	EXPECT_FLOAT_EQ(approachExposure(3.0f, 2.8f, 3.0f, 1.0f, 0.5f), 2.8f);
	EXPECT_FLOAT_EQ(approachExposure(2.0f, 10.0f, 3.0f, 1.0f, 0.0f), 2.0f);
}

// --- The settings ---

TEST(Exposure, ManualIsTheDefault)
{
	Scene scene;
	Camera& camera = scene.createNode("camera").addComponent<Camera>();
	EXPECT_EQ(camera.exposureMode(), ExposureMode::Manual);
	EXPECT_EQ(camera.currentExposure(), 15.0f);
	camera.setExposure(20.0f);	// the limits are only for the automatic one
	EXPECT_EQ(camera.currentExposure(), 20.0f);
	EXPECT_FLOAT_EQ(camera.exposureFactor(), 1.0f / (1.2f * std::exp2(20.0f)));
}

TEST(Exposure, WithoutAMeasureTheManualOneIsUsedInsideTheLimits)
{
	Scene scene;
	Camera& camera = scene.createNode("camera").addComponent<Camera>();
	camera.setExposure(20.0f);
	camera.setExposureMode(ExposureMode::Automatic);
	EXPECT_EQ(camera.exposureMode(), ExposureMode::Automatic);
	EXPECT_EQ(camera.currentExposure(), 16.0f);
	EXPECT_EQ(camera.exposure(), 20.0f);
	camera.setExposure(5.0f);
	EXPECT_EQ(camera.currentExposure(), 5.0f);
	EXPECT_FLOAT_EQ(camera.exposureFactor(), 1.0f / (1.2f * std::exp2(5.0f)));
	camera.setExposureLimits(6.0f, 8.0f);
	EXPECT_EQ(camera.currentExposure(), 6.0f);
	camera.setExposureMode(ExposureMode::Manual);
	EXPECT_EQ(camera.currentExposure(), 5.0f);
}

// --- With a GPU ---

namespace {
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

	class D3D12Exposure : public ::testing::Test {
	protected:
		// Not a multiple of the 8 pixels of a group.
		static constexpr std::uint32_t kWidth = 100;
		static constexpr std::uint32_t kHeight = 37;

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
			// Missing in Release: the messages are then not checked.
			if (SUCCEEDED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&_messages))))
				_messages->ClearStoredMessages();
			list = device->createCommandList();
			ASSERT_NE(list, nullptr);
			renderer = std::make_unique<Renderer>(*device, lattice::renderer::RendererDesc{ Format::RGBA8Unorm, depthFormat() });
			scene = std::make_unique<Scene>();
			scene->addSystem(*renderer);

			lattice::rhi::TextureDesc desc;
			desc.width = kWidth;
			desc.height = kHeight;
			desc.usage = lattice::rhi::TextureUsage::RenderTarget;
			desc.format = Format::RGBA8Unorm;
			target = device->createTexture(desc);
			if (depthFormat() != Format::Unknown) {
				desc.usage = lattice::rhi::TextureUsage::DepthTarget;
				desc.format = depthFormat();
				depth = device->createTexture(desc);
			}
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
			Logger::getInstance().clearSinks();
			Logger::getInstance().setMinLevel(_previousLevel);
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

		// In the Automatic mode, looking at the origin from 2 metres.
		Camera& makeCamera(int priority = 0)
		{
			Node& node = scene->createNode("camera");
			node.addComponent<Transform>(Vec3(0.0f, 0.0f, -2.0f));
			Camera& camera = node.addComponent<Camera>();
			camera.setAntiAliasing(lattice::renderer::AntiAliasing::None);	// each image stands alone
			camera.setPriority(priority);
			camera.setExposure(5.0f);
			camera.setExposureMode(ExposureMode::Automatic);
			return camera;
		}

		// A square that faces the camera at distance z from the origin, and gives out its own light.
		MaterialHandle makePanel(float size, float ev, float z = 0.0f)
		{
			const MaterialHandle material = renderer->createStandardMaterial("Panel");
			renderer->material(material)->set("baseColor", Vec4(0.0f, 0.0f, 0.0f, 1.0f));
			setBrightness(material, ev);
			Node& node = scene->createNode("panel");
			node.addComponent<Transform>(Vec3(0.0f, 0.0f, z), Quat::fromAxisAngle(Vec3::UNIT_X, lattice::math::toRadians(-90.0f)));
			node.addComponent<MeshRenderer>(renderer->createMesh(lattice::renderer::makePlane(size, size), "Panel"), material);
			return material;
		}
		void setBrightness(MaterialHandle material, float ev)
		{
			const float luminance = luminanceOf(ev);
			renderer->material(material)->set("emissive", Vec3(luminance, luminance, luminance));
		}

		// Draws a frame, and waits for it: the next one has its measure.
		void frame(float deltaTime = 0.0f)
		{
			scene->update(0.02f);
			renderer->updateBoxes(*scene);
			device->beginFrame();
			list->begin();
			renderer->render(*list, { target, depth, kWidth, kHeight, background }, 1.0f, deltaTime);
			list->end();
			device->submit(*list);
			device->endFrame();
			device->waitIdle();
		}

		std::vector<std::string> errors;
		Vec4 background{ 0.0f, 0.0f, 0.0f, 1.0f };
		TextureHandle target, depth;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
		std::unique_ptr<Renderer> renderer;
		std::unique_ptr<Scene> scene;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel = Level::Info;
	};

	class D3D12ExposureWithoutDepth : public D3D12Exposure {
	protected:
		[[nodiscard]] Format depthFormat() const override { return Format::Unknown; }
	};

	constexpr float kTolerance = 0.001f;
}

TEST_F(D3D12Exposure, TheShaderCountsEveryPixelOnce)
{
	// A flat image at 3 EV, drawn with an exposure of 0.5.
	const std::optional<lattice::rhi::ShaderBytecode> shader = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, "LatticeHistogram", lattice::rhi::ShaderStage::Compute);
	ASSERT_TRUE(shader.has_value());
	lattice::rhi::ComputePipelineDesc pipelineDesc;
	pipelineDesc.computeShader = &*shader;
	const lattice::rhi::ComputePipelineHandle pipeline = device->createComputePipeline(pipelineDesc);

	HistogramConstants constants;
	constants.width = kWidth;
	constants.height = kHeight;
	constants.exposure = 0.5f;
	const float color = luminanceOf(3.125f) * constants.exposure;

	const Histogram zeros{};
	lattice::rhi::BufferDesc bufferDesc;
	bufferDesc.usage = lattice::rhi::BufferUsage::Storage;
	bufferDesc.size = sizeof(zeros);
	bufferDesc.stride = 4;
	bufferDesc.initialData = zeros.data();
	const lattice::rhi::BufferHandle histogram = device->createBuffer(bufferDesc);
	lattice::rhi::TextureDesc imageDesc;
	imageDesc.usage = lattice::rhi::TextureUsage::RenderTarget;
	imageDesc.format = Format::RGBA16Float;
	imageDesc.width = kWidth;
	imageDesc.height = kHeight;
	imageDesc.clearColor = Vec4(color, color, color, 1.0f);
	const TextureHandle image = device->createTexture(imageDesc);

	device->beginFrame();
	list->begin();
	list->clearRenderTarget(image, imageDesc.clearColor);
	list->clearDepth(depth);
	list->barrier(image, ResourceState::RenderTarget, ResourceState::ShaderRead);
	list->barrier(depth, ResourceState::DepthWrite, ResourceState::ShaderRead);
	list->setComputePipeline(pipeline);
	list->setTexture(0, image);
	list->setTexture(1, depth);
	list->setStorageBuffer(0, histogram);
	list->setConstants(0, constants);
	list->dispatch((kWidth + 7) / 8, (kHeight + 7) / 8);
	list->barrier(histogram, ResourceState::ShaderWrite, ResourceState::ShaderWrite);
	constants.hasDepth = 1;	// nothing was drawn: this one adds nothing
	list->setConstants(0, constants);
	list->dispatch((kWidth + 7) / 8, (kHeight + 7) / 8);
	list->barrier(histogram, ResourceState::ShaderWrite, ResourceState::CopySource);
	const ReadbackHandle readback = list->readBuffer(histogram, 0, sizeof(Histogram));
	list->end();
	device->submit(*list);
	device->endFrame();
	device->waitIdle();

	const std::optional<ReadbackData> data = device->takeReadback(readback);
	ASSERT_TRUE(data.has_value());
	Histogram counts{};
	std::memcpy(counts.data(), data->pixels.data(), sizeof(counts));
	Histogram expected{};
	expected[stepAt(3.0f)] = kWidth * kHeight;
	EXPECT_EQ(counts, expected);
	device->destroy(pipeline);
}

// Several steps in each group of 8 x 8 pixels, and groups that go past the edges of the image.
TEST_F(D3D12Exposure, TheShaderCountsAMixedImage)
{
	constexpr std::uint32_t kImageWidth = 37;
	constexpr std::uint32_t kImageHeight = 21;
	constexpr std::array<std::uint8_t, 6> kGreys{ 0, 10, 23, 57, 120, 200 };	// far from the edges of their steps
	std::vector<std::byte> pixels;
	Histogram expected{};
	for (std::uint32_t y = 0; y < kImageHeight; ++y)
		for (std::uint32_t x = 0; x < kImageWidth; ++x) {
			const std::uint8_t grey = kGreys[(x * x + 3 * y) % kGreys.size()];
			pixels.insert(pixels.end(), { std::byte{ grey }, std::byte{ grey }, std::byte{ grey }, std::byte{ 255 } });
			++expected[grey == 0 ? 0 : stepAt(std::log2(static_cast<float>(grey) / 255.0f * 8.0f))];
		}

	const std::optional<lattice::rhi::ShaderBytecode> shader = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, "LatticeHistogram", lattice::rhi::ShaderStage::Compute);
	ASSERT_TRUE(shader.has_value());
	lattice::rhi::ComputePipelineDesc pipelineDesc;
	pipelineDesc.computeShader = &*shader;
	const lattice::rhi::ComputePipelineHandle pipeline = device->createComputePipeline(pipelineDesc);
	const Histogram zeros{};
	lattice::rhi::BufferDesc bufferDesc;
	bufferDesc.usage = lattice::rhi::BufferUsage::Storage;
	bufferDesc.size = sizeof(zeros);
	bufferDesc.stride = 4;
	bufferDesc.initialData = zeros.data();
	const lattice::rhi::BufferHandle histogram = device->createBuffer(bufferDesc);
	const std::array levels{ lattice::rhi::TextureLevel{ pixels.data() } };
	lattice::rhi::TextureDesc imageDesc;
	imageDesc.usage = lattice::rhi::TextureUsage::Sampled;
	imageDesc.format = Format::RGBA8Unorm;
	imageDesc.width = kImageWidth;
	imageDesc.height = kImageHeight;
	imageDesc.levels = levels;
	const TextureHandle image = device->createTexture(imageDesc);
	HistogramConstants constants;
	constants.width = kImageWidth;
	constants.height = kImageHeight;

	device->beginFrame();
	list->begin();
	list->setComputePipeline(pipeline);
	list->setTexture(0, image);
	list->setTexture(1, image);	// not read: hasDepth is 0
	list->setStorageBuffer(0, histogram);
	list->setConstants(0, constants);
	list->dispatch((kImageWidth + 7) / 8, (kImageHeight + 7) / 8);
	list->barrier(histogram, ResourceState::ShaderWrite, ResourceState::CopySource);
	const ReadbackHandle readback = list->readBuffer(histogram, 0, sizeof(Histogram));
	list->end();
	device->submit(*list);
	device->endFrame();
	device->waitIdle();

	const std::optional<ReadbackData> data = device->takeReadback(readback);
	ASSERT_TRUE(data.has_value());
	Histogram counts{};
	std::memcpy(counts.data(), data->pixels.data(), sizeof(counts));
	EXPECT_EQ(counts, expected);
	device->destroy(pipeline);
	device->destroy(histogram);
	device->destroy(image);
}

TEST_F(D3D12Exposure, TheFirstMeasureIsAppliedAtOnce)
{
	Camera& camera = makeCamera();
	makePanel(50.0f, 11.125f);
	frame();
	EXPECT_EQ(camera.currentExposure(), 5.0f);	// not measured yet
	frame();
	EXPECT_NEAR(camera.currentExposure(), 11.125f, kTolerance);
	// The same scene, drawn with another exposure: the measure does not move.
	frame(1.0f);
	frame(1.0f);
	EXPECT_NEAR(camera.currentExposure(), 11.125f, kTolerance);
}

TEST_F(D3D12Exposure, ThenItMovesAtItsSpeed)
{
	Camera& camera = makeCamera();
	const MaterialHandle panel = makePanel(50.0f, 6.125f);
	frame();
	frame();
	setBrightness(panel, 12.125f);
	frame(0.5f);	// still has the measure of the old one
	EXPECT_NEAR(camera.currentExposure(), 6.125f, kTolerance);
	frame(0.5f);
	EXPECT_NEAR(camera.currentExposure(), 7.625f, kTolerance);
	frame(10.0f);
	EXPECT_NEAR(camera.currentExposure(), 12.125f, kTolerance);

	setBrightness(panel, 6.125f);
	frame(0.0f);
	frame(0.5f);
	EXPECT_NEAR(camera.currentExposure(), 11.625f, kTolerance);
	camera.setExposureSpeed(3.0f, 4.0f);
	frame(0.5f);
	EXPECT_NEAR(camera.currentExposure(), 9.625f, kTolerance);
}

TEST_F(D3D12Exposure, TheLimitsAreForTheTarget)
{
	Camera& camera = makeCamera();
	const MaterialHandle panel = makePanel(50.0f, 14.125f);
	camera.setExposureLimits(2.0f, 10.0f);
	frame();
	frame();
	EXPECT_EQ(camera.currentExposure(), 10.0f);
	// It leaves the limit at once.
	setBrightness(panel, 0.125f);
	frame();
	frame(1.0f);
	EXPECT_NEAR(camera.currentExposure(), 9.0f, kTolerance);
	frame(100.0f);
	EXPECT_EQ(camera.currentExposure(), 2.0f);
}

TEST_F(D3D12Exposure, TheCompensationMakesTheImageBrighter)
{
	Camera& camera = makeCamera();
	makePanel(50.0f, 8.125f);
	camera.setExposureCompensation(1.5f);
	frame();
	frame();
	EXPECT_NEAR(camera.currentExposure(), 6.625f, kTolerance);
}

TEST_F(D3D12Exposure, TheBackgroundDoesNotCount)
{
	background = Vec4(1000.0f, 1000.0f, 1000.0f, 1.0f);
	Camera& camera = makeCamera();
	makePanel(0.5f, 4.125f);
	frame();
	frame();
	EXPECT_NEAR(camera.currentExposure(), 4.125f, kTolerance);
}

TEST_F(D3D12Exposure, AnEmptyImageKeepsTheExposure)
{
	Camera& camera = makeCamera();
	for (int i = 0; i < 4; ++i)
		frame(1.0f);
	EXPECT_EQ(camera.currentExposure(), 5.0f);
}

TEST_F(D3D12Exposure, ASmallLampChangesNothing)
{
	Camera& camera = makeCamera();
	makePanel(50.0f, 4.125f);
	makePanel(0.3f, 15.125f, -0.1f);
	frame();
	frame();
	EXPECT_NEAR(camera.currentExposure(), 4.125f, kTolerance);
}

// The Renderer has its own depth (ADR-0023, section 4).
TEST_F(D3D12ExposureWithoutDepth, TheBackgroundStillDoesNotCount)
{
	Camera& camera = makeCamera();
	const float gray = luminanceOf(9.125f) * camera.exposureFactor();	// the background is not multiplied by it
	background = Vec4(gray, gray, gray, 1.0f);
	makePanel(0.5f, 4.125f);
	frame();
	frame();
	EXPECT_NEAR(camera.currentExposure(), 4.125f, kTolerance);
}

TEST_F(D3D12Exposure, AResetForgetsTheOldImages)
{
	Camera& camera = makeCamera();
	const MaterialHandle panel = makePanel(50.0f, 6.125f);
	frame();
	frame();
	setBrightness(panel, 14.125f);
	camera.resetExposure();
	frame(1.0f);	// the measure on its way is of the old image
	EXPECT_NEAR(camera.currentExposure(), 6.125f, kTolerance);
	frame();
	EXPECT_NEAR(camera.currentExposure(), 14.125f, kTolerance);
}

TEST_F(D3D12Exposure, AManualCameraDoesNotMove)
{
	Camera& camera = makeCamera();
	makePanel(50.0f, 11.125f);
	frame();
	camera.setExposureMode(ExposureMode::Manual);
	frame(1.0f);
	frame(1.0f);
	EXPECT_EQ(camera.currentExposure(), 5.0f);
	// Back to the automatic one: the next measure is applied at once.
	camera.setExposureMode(ExposureMode::Automatic);
	frame();
	EXPECT_EQ(camera.currentExposure(), 5.0f);
	frame();
	EXPECT_NEAR(camera.currentExposure(), 11.125f, kTolerance);
}

TEST_F(D3D12Exposure, EachCameraHasItsOwn)
{
	Camera& first = makeCamera();
	const MaterialHandle panel = makePanel(50.0f, 11.125f);
	frame();
	Camera& second = makeCamera(1);	// takes over
	setBrightness(panel, 3.125f);
	frame();
	EXPECT_EQ(second.currentExposure(), 5.0f);	// the measure of the first one is not for it
	frame();
	EXPECT_NEAR(second.currentExposure(), 3.125f, kTolerance);
	EXPECT_EQ(first.currentExposure(), 5.0f);
	// Gone while a measure is on its way.
	second.node().setActive(false);
	frame();
	frame();
	EXPECT_NEAR(first.currentExposure(), 3.125f, kTolerance);
}

TEST_F(D3D12Exposure, AListNeverSubmittedDoesNotPileUp)
{
	Camera& camera = makeCamera();
	makePanel(50.0f, 7.125f);
	scene->update(0.02f);
	renderer->updateBoxes(*scene);
	for (int i = 0; i < 10; ++i) {
		device->beginFrame();
		list->begin();
		renderer->render(*list, { target, depth, kWidth, kHeight, background });
		list->end();
		device->endFrame();
	}
	device->waitIdle();
	for (int i = 0; i < 6; ++i)
		frame();
	EXPECT_NEAR(camera.currentExposure(), 7.125f, kTolerance);
}
