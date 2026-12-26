#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "Math/Vector.h"
#include "RHI/Buffer.h"
#include "RHI/CommandList.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"
#include "Renderer/Camera.h"
#include "Renderer/DepthPyramid.h"
#include "Renderer/ImagePyramid.h"
#include "Renderer/Material.h"
#include "Renderer/MeshRenderer.h"
#include "Renderer/Renderer.h"
#include "Renderer/Shapes.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

// ADR-0025, step 5: the depth and the previous image, smaller and smaller. Each level is compared with one computed here.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::AntiAliasing;
	using lattice::renderer::Camera;
	using lattice::renderer::DepthPyramid;
	using lattice::renderer::ImagePyramid;
	using lattice::renderer::Renderer;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::TextureUsage;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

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

	// One number in x for a depth, two in x and y for a motion.
	struct Image {
		std::uint32_t width = 0;
		std::uint32_t height = 0;
		std::vector<Vec3> pixels;
		[[nodiscard]] const Vec3& at(std::uint32_t x, std::uint32_t y) const { return pixels.at(static_cast<std::size_t>(y) * width + x); }
		// The nearest pixel inside.
		[[nodiscard]] const Vec3& near_(int x, int y) const
		{
			return at(static_cast<std::uint32_t>(std::clamp(x, 0, static_cast<int>(width) - 1)), static_cast<std::uint32_t>(std::clamp(y, 0, static_cast<int>(height) - 1)));
		}
	};

	struct Size {
		std::uint32_t width;
		std::uint32_t height;
	};
	// Even, odd at one level or another, thin, and the smallest.
	constexpr std::array<Size, 7> kSizes{ { { 64, 32 }, { 37, 23 }, { 11, 29 }, { 1, 9 }, { 13, 1 }, { 3, 2 }, { 1, 1 } } };

	class D3D12Pyramid : public ::testing::Test {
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

		void submit()
		{
			list->end();
			device->submit(*list);
			device->endFrame();
		}

		// Two textures of random pixels, for the image and the depth; first replaces the first one.
		struct Source {
			TextureHandle image;
			TextureHandle depth;
		};
		Source makeSource(const Size& size, const Vec4* first = nullptr)
		{
			std::mt19937 random(size.width * 100 + size.height);
			std::uniform_real_distribution<float> number(0.0f, 1.0f);
			std::vector<Vec4> pixels(static_cast<std::size_t>(size.width) * size.height);
			for (Vec4& pixel : pixels)
				pixel = Vec4(number(random), number(random) * 10.0f, number(random) * 1000.0f, number(random));
			if (first != nullptr)
				pixels[0] = *first;

			lattice::rhi::TextureDesc desc;
			desc.usage = TextureUsage::Storage;
			desc.format = Format::RGBA16Float;
			desc.width = size.width;
			desc.height = size.height;
			Source source;
			source.image = device->createTexture(desc);
			desc.format = Format::R32Float;
			source.depth = device->createTexture(desc);
			lattice::rhi::BufferDesc bufferDesc;
			bufferDesc.usage = lattice::rhi::BufferUsage::Storage;
			bufferDesc.size = pixels.size() * sizeof(Vec4);
			bufferDesc.stride = sizeof(Vec4);
			bufferDesc.initialData = pixels.data();
			const lattice::rhi::BufferHandle buffer = device->createBuffer(bufferDesc);
			const auto shader = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, "Pixels", lattice::rhi::ShaderStage::Compute);
			lattice::rhi::ComputePipelineDesc pipelineDesc;
			pipelineDesc.computeShader = shader ? &*shader : nullptr;
			const lattice::rhi::ComputePipelineHandle pipeline = device->createComputePipeline(pipelineDesc);

			device->beginFrame();
			list->begin();
			for (const TextureHandle texture : { source.image, source.depth })
				list->barrier(texture, ResourceState::ShaderRead, ResourceState::ShaderWrite);
			list->setComputePipeline(pipeline);
			list->setConstants(0, std::array<std::uint32_t, 4>{ size.width, size.height, 0, 0 });
			list->setBuffer(0, buffer);
			list->setStorageTexture(0, source.image);
			list->setStorageTexture(1, source.depth);
			list->dispatch((size.width + 7) / 8, (size.height + 7) / 8);
			for (const TextureHandle texture : { source.image, source.depth })
				list->barrier(texture, ResourceState::ShaderWrite, ResourceState::ShaderRead);
			submit();
			device->destroy(buffer);
			device->destroy(pipeline);
			return source;
		}
		void destroy(const Source& source)
		{
			device->destroy(source.image);
			device->destroy(source.depth);
		}

		// Of the format of the texture, by its number of channels: 1 float, or 2 or 4 halves.
		Image read(TextureHandle texture, std::size_t channels, std::uint32_t level = 0, ResourceState state = ResourceState::ShaderRead)
		{
			device->beginFrame();
			list->begin();
			list->barrier(texture, state, ResourceState::CopySource);
			const ReadbackHandle readback = list->readTexture(texture, level);
			list->barrier(texture, ResourceState::CopySource, state);
			submit();
			device->waitIdle();
			const auto data = device->takeReadback(readback);
			Image image;
			if (!data) {
				ADD_FAILURE() << "no data";
				return image;
			}
			image.width = data->width;
			image.height = data->height;
			for (std::size_t i = 0; i < static_cast<std::size_t>(data->width) * data->height; ++i) {
				if (channels == 1) {
					float value = 0.0f;
					std::memcpy(&value, data->pixels.data() + i * 4, 4);
					image.pixels.emplace_back(value, 0.0f, 0.0f);
					continue;
				}
				std::array<std::uint16_t, 4> half{};
				std::memcpy(half.data(), data->pixels.data() + i * channels * 2, channels * 2);
				image.pixels.emplace_back(static_cast<float>(fromHalf(half[0])), static_cast<float>(fromHalf(half[1])), static_cast<float>(fromHalf(half[2])));
			}
			return image;
		}

		// ---- With a Renderer: a camera at the origin that looks at +Z, with a field of view of 90 degrees.
		void makeScene()
		{
			renderer = std::make_unique<Renderer>(*device, lattice::renderer::RendererDesc{ Format::RGBA16Float, Format::D32Float });
			scene = std::make_unique<Scene>();
			scene->addSystem(*renderer);
			Node& cameraNode = scene->createNode("camera");
			cameraNode.addComponent<Transform>();
			camera = &cameraNode.addComponent<Camera>();
			camera->setFieldOfView(std::numbers::pi_v<float> / 2.0f);
			camera->setExposure(-std::log2(1.2f));	// light is multiplied by 1
			camera->setAntiAliasing(AntiAliasing::None);

			// It shines by itself: the same colour from everywhere.
			const lattice::renderer::MaterialHandle material = renderer->createStandardMaterial("Lamp");
			renderer->material(material)->set("baseColor", Vec4(0.0f, 0.0f, 0.0f, 1.0f));
			renderer->material(material)->set("emissive", Vec3(4.0f, 2.0f, 1.0f));
			lamp = &scene->createNode("lamp");
			lamp->addComponent<Transform>(Vec3(0.0f, 0.0f, 3.0f));
			lamp->addComponent<lattice::renderer::MeshRenderer>(renderer->createMesh(lattice::renderer::makeCube(), "Lamp"), material);
		}
		// Keeps the depth given to the window.
		void render(const Size& size)
		{
			lattice::rhi::TextureDesc desc;
			desc.usage = TextureUsage::RenderTarget;
			desc.format = Format::RGBA16Float;
			desc.width = size.width;
			desc.height = size.height;
			const TextureHandle target = device->createTexture(desc);
			desc.usage = TextureUsage::DepthTarget;
			desc.format = Format::D32Float;
			const TextureHandle depth = device->createTexture(desc);
			scene->update(0.02f);
			renderer->updateBoxes(*scene);
			device->beginFrame();
			list->begin();
			renderer->render(*list, { target, depth, size.width, size.height, Vec4(0.0f, 0.0f, 0.0f, 1.0f) }, 1.0f, 0.02f);
			submit();
			keepDepth(depth, size);
			device->destroy(target);
			device->destroy(depth);
		}

		// A depth target cannot be read back: a shader copies it.
		void keepDepth(TextureHandle depth, const Size& size)
		{
			lattice::rhi::TextureDesc desc;
			desc.usage = TextureUsage::Storage;
			desc.format = Format::R32Float;
			desc.width = size.width;
			desc.height = size.height;
			const TextureHandle copy = device->createTexture(desc);
			const auto shader = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, "CopyDepth", lattice::rhi::ShaderStage::Compute);
			lattice::rhi::ComputePipelineDesc pipelineDesc;
			pipelineDesc.computeShader = shader ? &*shader : nullptr;
			const lattice::rhi::ComputePipelineHandle pipeline = device->createComputePipeline(pipelineDesc);
			device->beginFrame();
			list->begin();
			list->barrier(depth, ResourceState::DepthWrite, ResourceState::ShaderRead);
			list->barrier(copy, ResourceState::ShaderRead, ResourceState::ShaderWrite);
			list->setComputePipeline(pipeline);
			list->setTexture(0, depth);
			list->setStorageTexture(0, copy);
			list->dispatch(size.width, size.height);	// enough, whatever the size of the groups
			list->barrier(copy, ResourceState::ShaderWrite, ResourceState::ShaderRead);
			submit();
			windowDepth = read(copy, 1);
			device->destroy(copy);
			device->destroy(pipeline);
		}

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
		std::unique_ptr<Renderer> renderer;
		std::unique_ptr<Scene> scene;
		Camera* camera = nullptr;
		Node* lamp = nullptr;
		Image windowDepth;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel = Level::Info;
	};
}

TEST_F(D3D12Pyramid, EachDepthIsTheClosestOfThePixelsItCovers)
{
	const std::unique_ptr<DepthPyramid> pyramid = DepthPyramid::create(*device);
	ASSERT_NE(pyramid, nullptr);
	for (const Size& size : kSizes) {
		SCOPED_TRACE(testing::Message() << size.width << " x " << size.height);
		ASSERT_TRUE(pyramid->resize(size.width, size.height));
		const Source source = makeSource(size);
		device->beginFrame();
		list->begin();
		pyramid->update(*list, source.depth);
		submit();
		const Image depth = read(source.depth, 1);
		ASSERT_EQ(pyramid->levelCount(), lattice::rhi::maxTextureLevels(size.width, size.height));
		for (std::uint32_t level = 0; level < pyramid->levelCount(); ++level) {
			const Image found = read(pyramid->texture(), 1, level);
			ASSERT_EQ(found.width, std::max(1u, size.width >> level));
			ASSERT_EQ(found.height, std::max(1u, size.height >> level));
			// From the pixels of the scene, and not from the level before: none is forgotten on the way.
			std::vector<float> closest(found.pixels.size(), 0.0f);
			for (std::uint32_t y = 0; y < size.height; ++y)
				for (std::uint32_t x = 0; x < size.width; ++x) {
					float& cell = closest[static_cast<std::size_t>(std::min(y >> level, found.height - 1)) * found.width + std::min(x >> level, found.width - 1)];
					cell = std::max(cell, depth.at(x, y).x);
				}
			for (std::size_t i = 0; i < closest.size(); ++i)
				EXPECT_EQ(found.pixels[i].x, closest[i]) << "level " << level << ", pixel " << i;
		}
		destroy(source);
	}
}

TEST_F(D3D12Pyramid, EachImageIsTheOneBeforeBlurredAtHalfItsSize)
{
	const std::unique_ptr<ImagePyramid> pyramid = ImagePyramid::create(*device);
	ASSERT_NE(pyramid, nullptr);
	for (const Size& size : kSizes) {
		SCOPED_TRACE(testing::Message() << size.width << " x " << size.height);
		ASSERT_TRUE(pyramid->resize(size.width, size.height));
		const Source source = makeSource(size);
		device->beginFrame();
		list->begin();
		pyramid->update(*list, source.image);
		submit();
		Image before = read(source.image, 4);
		for (std::uint32_t level = 0; level < pyramid->levelCount(); ++level) {
			const Image found = read(pyramid->texture(), 4, level);
			ASSERT_EQ(found.width, std::max(1u, before.width / 2));
			ASSERT_EQ(found.height, std::max(1u, before.height / 2));
			const double ratioX = static_cast<double>(before.width) / found.width;
			const double ratioY = static_cast<double>(before.height) / found.height;
			for (std::uint32_t y = 0; y < found.height; ++y)
				for (std::uint32_t x = 0; x < found.width; ++x) {
					const double placeX = (x + 0.5) * ratioX;
					const double placeY = (y + 0.5) * ratioY;
					std::array<double, 3> sum{};
					double all = 0.0;
					for (int j = -3; j <= 3; ++j)
						for (int i = -3; i <= 3; ++i) {
							const int column = static_cast<int>(std::floor(placeX - 0.5)) + i;
							const int row = static_cast<int>(std::floor(placeY - 0.5)) + j;
							const double awayX = std::abs(column + 0.5 - placeX);
							const double awayY = std::abs(row + 0.5 - placeY);
							double part = 0.0;
							if (level > 0) {	// a Gaussian, over the 6 closest pixels each way
								if (i > -3 && j > -3)
									part = std::exp(-(awayX * awayX + awayY * awayY) / (2.0 * 1.1 * 1.1));
							} else {			// two linear reads each way, a quarter of the result from its centre
								const auto linear = [](double away, double ratio) { return std::max(0.0, 1.0 - std::abs(away - ratio / 4.0)) + std::max(0.0, 1.0 - std::abs(away + ratio / 4.0)); };
								part = linear(column + 0.5 - placeX, ratioX) * linear(row + 0.5 - placeY, ratioY);
							}
							for (std::size_t c = 0; c < 3; ++c)
								sum[c] += before.near_(column, row)[c] * part;
							all += part;
						}
					for (std::size_t c = 0; c < 3; ++c)
						EXPECT_NEAR(found.at(x, y)[c], sum[c] / all, sum[c] / all * 0.005 + 1e-4) << "level " << level << ", pixel " << x << ", " << y << ", colour " << c;
				}
			before = found;
		}
		destroy(source);
	}
}

// It would stay in the reflections for ever, and spread.
TEST_F(D3D12Pyramid, WhatIsNotANumberIsRemoved)
{
	const std::unique_ptr<ImagePyramid> pyramid = ImagePyramid::create(*device);
	ASSERT_NE(pyramid, nullptr);
	ASSERT_TRUE(pyramid->resize(16, 16));
	const Vec4 wrong(std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -1.0f, 0.0f);
	const Source source = makeSource({ 16, 16 }, &wrong);
	device->beginFrame();
	list->begin();
	pyramid->update(*list, source.image);
	submit();
	constexpr float kLargest = 65504.0f;	// of a half: fromHalf gives more for what is infinite or not a number
	EXPECT_GT(std::abs(read(source.image, 4).at(0, 0).x), kLargest);
	EXPECT_GT(std::abs(read(source.image, 4).at(0, 0).y), kLargest);
	for (std::uint32_t level = 0; level < pyramid->levelCount(); ++level)
		for (const Vec3& pixel : read(pyramid->texture(), 4, level).pixels)
			for (std::size_t c = 0; c < 3; ++c) {
				EXPECT_LE(pixel[c], kLargest) << "level " << level << ", colour " << c;
				EXPECT_GE(pixel[c], 0.0f);
			}
	destroy(source);
}

TEST_F(D3D12Pyramid, TheRendererFillsBoth)
{
	makeScene();
	render({ 63, 41 });
	const Image depth = read(renderer->depthPyramid(), 1);
	ASSERT_EQ(depth.pixels.size(), windowDepth.pixels.size());
	for (std::size_t i = 0; i < depth.pixels.size(); ++i)
		ASSERT_EQ(depth.pixels[i].x, windowDepth.pixels[i].x) << i;
	EXPECT_GT(depth.at(31, 20).x, 0.0f);
	EXPECT_EQ(depth.at(0, 0).x, 0.0f);

	const Image image = read(renderer->imagePyramid(), 4);
	EXPECT_EQ(image.width, 31u);
	EXPECT_EQ(image.height, 20u);
	EXPECT_EQ(image.at(15, 10), Vec3(4.0f, 2.0f, 1.0f));	// before the tone mapping
	EXPECT_EQ(image.at(0, 0), Vec3(0.0f));

	// The depth has the size of the scene, the image the one of the window.
	camera->setAntiAliasing(AntiAliasing::Temporal);
	camera->setRenderScale(0.5f);
	render({ 80, 60 });
	EXPECT_EQ(read(renderer->depthPyramid(), 1).width, 40u);
	EXPECT_EQ(read(renderer->imagePyramid(), 4).width, 40u);	// half of 80
	EXPECT_NEAR(read(renderer->imagePyramid(), 4).at(20, 15).x, 4.0f, 0.01f);

	renderer->setReflectionSettings({ .screen = false });
	render({ 80, 60 });
	EXPECT_TRUE(renderer->depthPyramid().isNull());
	EXPECT_TRUE(renderer->imagePyramid().isNull());
	renderer->setReflectionSettings({});
	render({ 80, 60 });
	EXPECT_NEAR(read(renderer->imagePyramid(), 4).at(20, 15).x, 4.0f, 0.01f);
}

// The motion says where a point was in the previous image: this is where its colour is.
TEST_F(D3D12Pyramid, TheMotionFindsAPointInThePreviousImage)
{
	makeScene();
	const Size size{ 64, 64 };
	render(size);
	const Image previous = read(renderer->imagePyramid(), 4);
	lamp->transform()->setPosition(Vec3(1.5f, 0.0f, 3.0f));
	render(size);
	const Image motion = read(renderer->motionTexture(), 2, 0, ResourceState::RenderTarget);
	const Image image = read(renderer->imagePyramid(), 4);

	std::uint32_t uncovered = 0;
	for (std::uint32_t y = 0; y < 32; ++y)
		for (std::uint32_t x = 0; x < 32; ++x) {
			// Well inside the lamp: on its edges, the pixels are mixed with the background.
			bool isInside = true;
			for (int j = -1; j <= 1; ++j)
				for (int i = -1; i <= 1; ++i)
					isInside = isInside && image.near_(static_cast<int>(x) + i, static_cast<int>(y) + j) == Vec3(4.0f, 2.0f, 1.0f);
			if (!isInside)
				continue;
			const Vec3 moved = motion.at(x * 2, y * 2);
			EXPECT_LT(moved.x, -0.1f);
			const int column = static_cast<int>(std::floor((x + 0.5f) + moved.x * 32.0f));
			const int row = static_cast<int>(std::floor((y + 0.5f) + moved.y * 32.0f));
			EXPECT_EQ(previous.near_(column, row), Vec3(4.0f, 2.0f, 1.0f)) << x << ", " << y;
			uncovered += previous.at(x, y) == Vec3(0.0f) ? 1 : 0;
		}
	EXPECT_GT(uncovered, 10u);	// without the motion, the background would be found
}
