#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <d3d12sdklayers.h>

#include "D3D12/Device.h"
#include "Logging/Logger.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "RHI/CommandList.h"
#include "RHI/Format.h"
#include "RHI/Readback.h"
#include "RHI/Sampler.h"
#include "RHI/Texture.h"
#include "Renderer/Material.h"
#include "Renderer/Mesh.h"
#include "Renderer/Renderer.h"
#include "Renderer/ShadowMaps.h"
#include "Renderer/Shapes.h"
#include "Renderer/SkyLight.h"
#include "Renderer/SurfaceConstants.h"

// ADR-0021, step 5: the materials of the Renderer, drawn. The surfaces are in tests/Surfaces/, compiled
// by lattice_add_surfaces. These tests need a GPU that runs Direct3D 12; on a machine without one (CI),
// they are skipped.

namespace {
	using lattice::Logger;
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::math::Mat4;
	using lattice::math::Vec2;
	using lattice::math::Vec3;
	using lattice::math::Vec4;
	using lattice::renderer::FrameConstants;
	using lattice::renderer::Material;
	using lattice::renderer::MaterialHandle;
	using lattice::renderer::Mesh;
	using lattice::renderer::ObjectConstants;
	using lattice::renderer::Renderer;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackData;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::TextureHandle;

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

	class D3D12Surface : public ::testing::Test {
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
			renderer = std::make_unique<Renderer>(*device, lattice::renderer::RendererDesc{ Format::RGBA16Float, Format::Unknown });
			// Missing in Release: the messages are then not checked.
			if (SUCCEEDED(device->nativeDevice().QueryInterface(IID_PPV_ARGS(&_messages))))
				_messages->ClearStoredMessages();
		}

		void TearDown() override
		{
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

		Material& make(std::string_view surface)
		{
			return *renderer->material(renderer->createMaterial({ .surface = surface, .name = "Test" }));
		}

		// A texture of one row of RGBA pixels.
		TextureHandle texture(const std::vector<std::array<std::uint8_t, 4>>& row)
		{
			const lattice::rhi::TextureLevel level{ row.data() };
			lattice::rhi::TextureDesc desc;
			desc.usage = lattice::rhi::TextureUsage::Sampled;
			desc.format = Format::RGBA8Unorm;
			desc.width = static_cast<std::uint32_t>(row.size());
			desc.height = 1;
			desc.levels = { &level, 1 };
			return device->createTexture(desc);
		}

		// A plane turned towards the viewer, which fills a target of 8 x 8 pixels, drawn with material.
		// With skyLight, it is only lit by it, and seen from eye. isTurned: twice as wide, then a quarter turn to the
		// left, so that the right of its image is at the top.
		std::optional<ReadbackData> draw(const Material& material, const lattice::renderer::SkyLight* skyLight = nullptr, const Vec3& eye = Vec3(0.0f), bool isTurned = false)
		{
			lattice::rhi::TextureDesc desc;
			desc.usage = lattice::rhi::TextureUsage::RenderTarget;
			desc.format = Format::RGBA16Float;
			desc.width = 8;
			desc.height = 8;
			const TextureHandle target = device->createTexture(desc);
			desc.usage = lattice::rhi::TextureUsage::DepthTarget;
			desc.format = Format::D32Float;
			const TextureHandle depth = device->createTexture(desc);
			const lattice::rhi::PipelineHandle depthFirst = depthPipeline();
			const Mesh mesh = *renderer->mesh(renderer->createMesh(lattice::renderer::makePlane(2.0f, 2.0f)));

			// The plane faces up (+y): this turns it to face -z, the top of its image upwards.
			ObjectConstants object;
			object.world = Mat4::rotationX(-1.57079633f);
			object.normalMatrix = object.world;	// a rotation is its own inverse transpose
			if (isTurned) {
				const Mat4 turn = Mat4::rotationZ(1.57079633f);
				object.normalMatrix = turn * object.world;	// the stretch does not change this normal
				object.world = turn * Mat4::scaling(Vec3(2.0f, 1.0f, 1.0f)) * object.world;
			}
			FrameConstants frame;
			frame.viewProjection = Mat4::translation(Vec3(0.0f, 0.0f, 0.5f));	// no perspective
			// This light alone shows the base colour as it is, if the surface is not a metal.
			frame.ambientSky = Vec3(3.14159265f, 3.14159265f, 3.14159265f);
			frame.ambientGround = frame.ambientSky;
			if (skyLight != nullptr) {
				frame.ambientSky = frame.ambientGround = Vec3(0.0f);
				frame.hasSky = 1;
				frame.skyIlluminance = Vec3(1.0f);
				frame.eye = eye;
			}

			device->beginFrame();
			list->begin();
			list->clearRenderTarget(target, desc.clearColor);
			list->clearDepth(depth);
			list->setRenderTarget({}, depth);
			list->setViewport({ 0.0f, 0.0f, 8.0f, 8.0f });
			list->setScissor({ 0, 0, 8, 8 });
			list->setVertexBuffer(mesh.vertices);
			list->setIndexBuffer(mesh.indices);
			list->setConstants(lattice::renderer::kFrameSlot, frame);
			list->setConstants(lattice::renderer::kObjectSlot, object);
			// A surface is only drawn where the first pass has put its depth (ADR-0023, section 3).
			list->setPipeline(depthFirst);
			list->drawIndexed(mesh.indexCount, mesh.firstIndex, static_cast<std::int32_t>(mesh.firstVertex));
			list->setRenderTarget(target, depth);
			list->setPipeline(material.pipeline());
			list->setConstants(lattice::renderer::kLocalLightsSlot, lattice::renderer::LocalLightsConstants{});	// none
			// No shadows; the slots must be set all the same.
			const std::uint32_t zeros[20]{};
			lattice::rhi::BufferDesc empty;
			empty.usage = lattice::rhi::BufferUsage::Storage;
			empty.initialData = zeros;
			empty.size = empty.stride = 4;
			const lattice::rhi::BufferHandle table = device->createBuffer(empty);
			empty.size = empty.stride = sizeof(lattice::renderer::ShadowMapConstants);
			const lattice::rhi::BufferHandle maps = device->createBuffer(empty);
			lattice::rhi::TextureDesc noPool;
			noPool.usage = lattice::rhi::TextureUsage::Sampled;
			noPool.format = Format::RGBA8Unorm;
			noPool.width = noPool.height = 1;
			const lattice::rhi::TextureLevel texel{ zeros };
			noPool.levels = { &texel, 1 };
			const TextureHandle pool = device->createTexture(noPool);
			list->setTexture(lattice::renderer::kShadowPoolSlot, pool);
			list->setBuffer(lattice::renderer::kShadowTableSlot, table);
			list->setBuffer(lattice::renderer::kShadowMapsSlot, maps);
			list->setBuffer(lattice::renderer::kShadowCountersSlot, table);
			// The same for the sky.
			lattice::rhi::TextureDesc noSky;
			noSky.usage = lattice::rhi::TextureUsage::Storage;
			noSky.format = Format::RGBA16Float;
			noSky.width = noSky.height = 1;
			noSky.isCube = true;
			const TextureHandle noCube = device->createTexture(noSky);
			lattice::rhi::SamplerDesc clamped;
			clamped.addressU = clamped.addressV = lattice::rhi::AddressMode::Clamp;
			list->setTexture(lattice::renderer::kSkyCubeSlot, skyLight != nullptr ? skyLight->cube() : noCube);
			list->setTexture(lattice::renderer::kReflectionTableSlot, skyLight != nullptr ? skyLight->table() : pool);
			list->setTexture(lattice::renderer::kSkyColorsSlot, skyLight != nullptr ? skyLight->colors() : pool);
			list->setSampler(lattice::renderer::kSkySamplerSlot, device->createSampler(clamped));
			for (const std::uint32_t slot : { lattice::renderer::kDepthPyramidSlot, lattice::renderer::kImagePyramidSlot, lattice::renderer::kMotionSlot })
				list->setTexture(slot, pool);
			material.bind(*list);
			list->drawIndexed(mesh.indexCount, mesh.firstIndex, static_cast<std::int32_t>(mesh.firstVertex));
			list->barrier(target, ResourceState::RenderTarget, ResourceState::CopySource);
			const ReadbackHandle readback = list->readTexture(target);
			list->end();
			device->submit(*list);
			device->endFrame();
			device->waitIdle();
			device->destroy(target);
			device->destroy(depth);
			device->destroy(depthFirst);
			device->destroy(table);
			device->destroy(maps);
			device->destroy(pool);
			device->destroy(noCube);
			return readback.isNull() ? std::nullopt : device->takeReadback(readback);
		}

		// The first pass over the objects, without the motion.
		lattice::rhi::PipelineHandle depthPipeline()
		{
			const auto vertexShader = lattice::rhi::loadShader(lattice::rhi::Backend::D3D12, "LatticeMotion", lattice::rhi::ShaderStage::Vertex);
			if (!vertexShader)
				return {};
			const lattice::rhi::VertexAttribute position{ "POSITION", Format::RGB32Float, 0 };
			lattice::rhi::PipelineDesc desc;
			desc.vertexShader = &*vertexShader;
			desc.vertexAttributes = { &position, 1 };
			desc.vertexStride = sizeof(lattice::renderer::Vertex);
			desc.depthFormat = Format::D32Float;
			return device->createPipeline(desc);
		}

		static void expectColor(const Vec4& pixel, const Vec3& color, float epsilon = 0.01f)
		{
			EXPECT_NEAR(pixel.x, color.x, epsilon);
			EXPECT_NEAR(pixel.y, color.y, epsilon);
			EXPECT_NEAR(pixel.z, color.z, epsilon);
			EXPECT_EQ(pixel.w, 1.0f);
		}

		std::vector<std::string> errors;
		std::unique_ptr<lattice::d3d12::Device> device;
		std::unique_ptr<lattice::rhi::CommandList> list;
		std::unique_ptr<Renderer> renderer;
	private:
		Microsoft::WRL::ComPtr<ID3D12InfoQueue> _messages;
		Level _previousLevel{ Level::Info };
	};
}

// --- Creation ---

TEST_F(D3D12Surface, MaterialsOfOneSurfaceShareItsPipeline)
{
	const Material& first = make("Values");
	const Material& second = make("Values");
	const Material& other = make("Normals");
	EXPECT_NE(&first, &second);
	EXPECT_EQ(first.pipeline(), second.pipeline());
	EXPECT_FALSE(first.pipeline() == other.pipeline());
	EXPECT_EQ(first.surfaceName(), "Values");
}

TEST_F(D3D12Surface, AnUnknownSurfaceIsAnError)
{
	EXPECT_TRUE(renderer->createMaterial({ .surface = "Missing", .name = "Wood" }).isNull());
	expectErrors({ "Missing.surface.ps.d3d12.shader", "\"Wood\": its surface Missing" });
}

TEST_F(D3D12Surface, ADestroyedMaterialIsNoLongerFound)
{
	const MaterialHandle first = renderer->createMaterial({ .surface = "Values" });
	const MaterialHandle second = renderer->createMaterial({ .surface = "Values" });
	Material* kept = renderer->material(second);
	renderer->destroy(first);
	EXPECT_EQ(renderer->material(first), nullptr);
	for (int i = 0; i < 50; ++i)
		EXPECT_FALSE(renderer->createMaterial({ .surface = "Values" }).isNull());
	EXPECT_EQ(renderer->material(first), nullptr);	// its slot has another one now
	EXPECT_EQ(renderer->material(second), kept);	// a material never moves

	renderer->destroy(MaterialHandle{});	// nothing
	renderer->destroy(first);
	expectErrors({ "material that no longer exists" });
}

TEST_F(D3D12Surface, TheRendererReleasesItsPipelines)
{
	const lattice::rhi::PipelineHandle pipeline = make("Values").pipeline();
	EXPECT_NE(device->pipeline(pipeline), nullptr);
	renderer.reset();
	device->waitIdle();
	EXPECT_EQ(device->pipeline(pipeline), nullptr);
}

// --- Drawing ---

TEST_F(D3D12Surface, ItsValuesReachTheShader)
{
	Material& material = make("Values");
	material.set("one", 1.0f);
	material.set("two", Vec2(50.0f, 2.0f));
	material.set("three", Vec3(50.0f, 50.0f, 4.0f));
	material.set("four", Vec4(50.0f, 50.0f, 50.0f, 0.25f));
	std::optional<ReadbackData> data = draw(material);
	ASSERT_TRUE(data.has_value());
	expectColor(pixelAt(*data, 0, 0), Vec3(3.0f, 4.0f, 0.25f));	// 1 + 2: the default textures are white
	expectColor(pixelAt(*data, 7, 7), Vec3(3.0f, 4.0f, 0.25f));

	material.set("one", 0.0f);
	data = draw(material);
	ASSERT_TRUE(data.has_value());
	expectColor(pixelAt(*data, 0, 0), Vec3(2.0f, 4.0f, 0.25f));
}

TEST_F(D3D12Surface, ItsTexturesAndSamplersReachTheShader)
{
	Material& material = make("Values");
	material.set("one", 1.0f);
	material.set("three", Vec3(0.0f, 0.0f, 1.0f));
	material.set("four", Vec4(0.0f, 0.0f, 0.0f, 1.0f));
	const TextureHandle halves = texture({ { 255, 0, 0, 255 }, { 0, 255, 0, 255 } });
	const TextureHandle blue = texture({ { 255, 0, 255, 255 } });
	material.setTexture("firstMap", halves);
	material.setSampler("firstSampler", device->createSampler({ lattice::rhi::Filter::Nearest, lattice::rhi::Filter::Nearest }));
	std::optional<ReadbackData> data = draw(material);
	ASSERT_TRUE(data.has_value());
	expectColor(pixelAt(*data, 3, 4), Vec3(1.0f, 0.0f, 0.0f));	// sharp in the middle: the sampler is the nearest one
	expectColor(pixelAt(*data, 4, 4), Vec3(0.0f, 1.0f, 0.0f));

	material.setTexture("lastMap", blue);	// t7: multiplied by the first one
	data = draw(material);
	ASSERT_TRUE(data.has_value());
	expectColor(pixelAt(*data, 0, 0), Vec3(1.0f, 0.0f, 0.0f));
	expectColor(pixelAt(*data, 7, 0), Vec3(0.0f, 0.0f, 0.0f));

	// Null: white again, and smooth again.
	material.setTexture("lastMap", {});
	material.setSampler("firstSampler", {});
	data = draw(material);
	ASSERT_TRUE(data.has_value());
	const Vec4 middle = pixelAt(*data, 3, 4);
	EXPECT_GT(middle.x, 0.5f);
	EXPECT_GT(middle.y, 0.1f);
	EXPECT_LT(middle.y, 0.5f);
}

TEST_F(D3D12Surface, ASurfaceReceivesThePointInTheWorld)
{
	const std::optional<ReadbackData> data = draw(make("Normals"));	// without values nor textures
	ASSERT_TRUE(data.has_value());
	expectColor(pixelAt(*data, 0, 0), Vec3(0.0f, 0.0f, -1.0f));	// left: the normal, turned with the plane
	expectColor(pixelAt(*data, 7, 0), Vec3(0.875f, 0.875f, 0.0f));	// right: the position, u to the right
	expectColor(pixelAt(*data, 7, 7), Vec3(0.875f, -0.875f, 0.0f));
}

TEST_F(D3D12Surface, ASurfaceReceivesTheTangent)
{
	const Material& material = make("Tangents");
	std::optional<ReadbackData> data = draw(material);
	ASSERT_TRUE(data.has_value());
	expectColor(pixelAt(*data, 0, 4), Vec3(1.0f, 0.0f, 0.0f));
	expectColor(pixelAt(*data, 7, 4), Vec3(-1.0f, -1.0f, -1.0f));

	// It turns and stretches with the surface; its side does not change.
	data = draw(material, nullptr, Vec3(0.0f), true);
	ASSERT_TRUE(data.has_value());
	expectColor(pixelAt(*data, 0, 4), Vec3(0.0f, 2.0f, 0.0f));
	expectColor(pixelAt(*data, 7, 4), Vec3(-1.0f, -1.0f, -1.0f));
}

// --- The surface of the engine ---

TEST_F(D3D12Surface, AStandardMaterialIsWhite)
{
	const MaterialHandle handle = renderer->createStandardMaterial("Plain");
	ASSERT_FALSE(handle.isNull());
	Material& material = *renderer->material(handle);
	EXPECT_EQ(material.surfaceName(), "Standard");
	EXPECT_EQ(material.name(), "Plain");
	std::optional<ReadbackData> data = draw(material);
	ASSERT_TRUE(data.has_value());
	expectColor(pixelAt(*data, 4, 4), Vec3(1.0f, 1.0f, 1.0f));

	// Every value has the type its documentation says, and the colour multiplies the image.
	material.set("baseColor", Vec4(0.5f, 0.5f, 1.0f, 1.0f));
	material.set("emissive", Vec3(0.0f, 0.0f, 0.0f));
	material.set("metallic", 0.0f);
	material.set("roughness", 0.8f);
	material.setTexture("baseColorMap", texture({ { 255, 0, 255, 255 } }));
	data = draw(material);
	ASSERT_TRUE(data.has_value());
	expectColor(pixelAt(*data, 4, 4), Vec3(0.5f, 0.0f, 1.0f));
}

// ADR-0025, step 4: in a sky of one colour, what sends back all the light it receives cannot be seen.
TEST_F(D3D12Surface, AWhiteObjectIsInvisibleInAWhiteSky)
{
	const std::unique_ptr<lattice::renderer::SkyLight> light = lattice::renderer::SkyLight::create(*device);
	ASSERT_NE(light, nullptr);
	lattice::rhi::TextureDesc desc;
	desc.usage = lattice::rhi::TextureUsage::RenderTarget;
	desc.format = Format::RGBA16Float;
	desc.width = 192;
	desc.height = 108;
	desc.clearColor = Vec4(0.5f, 1.0f, 2.0f, 1.0f);
	const TextureHandle view = device->createTexture(desc);
	device->beginFrame();
	list->begin();
	list->clearRenderTarget(view, desc.clearColor);
	list->barrier(view, ResourceState::RenderTarget, ResourceState::ShaderRead);
	EXPECT_TRUE(light->update(*list, view, true, Vec3(0.0f, 1.0f, 0.0f), 0.0f));
	list->end();
	device->submit(*list);
	device->endFrame();

	Material& material = *renderer->material(renderer->createStandardMaterial("White"));
	for (const float metallic : { 1.0f, 0.0f })
		for (const float roughness : { 0.0f, 0.1f, 0.3f, 0.5f, 0.8f, 1.0f })
			for (const float distance : { 0.1f, 1.0f, 10.0f }) {	// from grazing angles to the front
				SCOPED_TRACE(testing::Message() << "metallic " << metallic << ", roughness " << roughness << ", distance " << distance);
				material.set("metallic", metallic);
				material.set("roughness", roughness);
				const std::optional<ReadbackData> data = draw(material, light.get(), Vec3(0.0f, 0.0f, -distance));
				ASSERT_TRUE(data.has_value());
				for (std::uint32_t y = 0; y < 8; ++y)
					for (std::uint32_t x = 0; x < 8; ++x)
						expectColor(pixelAt(*data, x, y), Vec3(0.5f, 1.0f, 2.0f), 0.01f);
			}
	device->destroy(view);
}

TEST_F(D3D12Surface, WithoutADescriptionItIsStandard)
{
	const MaterialHandle handle = renderer->createMaterial({});
	ASSERT_FALSE(handle.isNull());
	EXPECT_EQ(renderer->material(handle)->surfaceName(), "Standard");
}
