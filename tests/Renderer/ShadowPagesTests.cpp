#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "Geometry/AABB.h"
#include "Geometry/DynamicBVH.h"
#include "Logging/Logger.h"
#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "RHI/CommandList.h"
#include "RHI/Pipeline.h"
#include "RHI/Readback.h"
#include "RHI/Shader.h"
#include "RHI/Texture.h"
#include "Renderer/Camera.h"
#include "Renderer/Light.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/Renderer.h"
#include "Renderer/ShadowMaps.h"
#include "Renderer/Shapes.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"
#include "Support/DeviceTest.h"

// ADR-0024, section 4: the pages of the shadow maps that an image asks for, the places they get, and the
// objects drawn in them. These tests run on each backend.

namespace {
	using lattice::tests::DeviceTest;
	using lattice::Logger;
	using lattice::geometry::AABB;
	using lattice::logging::Level;
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::renderer::Camera;
	using lattice::renderer::Light;
	using lattice::renderer::MeshComponent;
	using lattice::renderer::Renderer;
	using lattice::renderer::ShadowSettings;
	using lattice::renderer::kClipmapPages;
	using lattice::renderer::kMaxSunMaps;
	using lattice::renderer::kPageGiven;
	using lattice::renderer::kPageToDraw;
	using lattice::renderer::kPagesPerMap;
	using lattice::rhi::BufferHandle;
	using lattice::rhi::Format;
	using lattice::rhi::ReadbackHandle;
	using lattice::rhi::ResourceState;
	using lattice::rhi::TextureHandle;
	using lattice::rhi::TextureUsage;
	using lattice::scene::Node;
	using lattice::scene::Scene;
	using lattice::scene::Transform;

	constexpr float kQuarterTurn = std::numbers::pi_v<float> / 2.0f;

	// A page of a map, from its top left.
	struct Page {
		std::uint32_t map;
		std::uint32_t x;
		std::uint32_t y;
		auto operator<=>(const Page&) const = default;
	};
	std::ostream& operator<<(std::ostream& os, const Page& page)
	{
		return os << "map " << page.map << " (" << page.x << ", " << page.y << ')';
	}

	// A floor of 200 m at the height 0, under a sun at noon. The camera is 2 m above (1, 1), looks down, and sees 4 m
	// of it: from -1 to 3.
	class GpuShadowPages : public DeviceTest {
	protected:
		void SetUp() override
		{
			DeviceTest::SetUp();
			if (list == nullptr)
				return;
			renderer = std::make_unique<Renderer>(*device);
			renderer->setShadowSettings({ .poolSize = 1024, .cache = false });	// 64 pages, only those of the frame
			scene = std::make_unique<Scene>();
			scene->addSystem(*renderer);
			cameraNode = &scene->createNode("camera");
			cameraNode->addComponent<Transform>(Vec3(1.0f, 2.0f, 1.0f)).setRotation(Quat::fromEuler(kQuarterTurn, 0.0f, 0.0f));
			camera = &cameraNode->addComponent<Camera>();
			camera->setFieldOfView(kQuarterTurn);
			camera->setAntiAliasing(lattice::renderer::AntiAliasing::None);
			floor = &scene->createNode("floor");
			floor->addComponent<Transform>();
			floor->addComponent<MeshComponent>(renderer->createMesh(lattice::renderer::makePlane(200.0f, 200.0f)), renderer->createStandardMaterial());
			sun = &addSun(Quat::fromEuler(kQuarterTurn, 0.0f, 0.0f));

			const auto shader = lattice::rhi::loadShader(backend(), "CopyDepth", lattice::rhi::ShaderStage::Compute);
			ASSERT_TRUE(shader.has_value());
			lattice::rhi::ComputePipelineDesc pipeline;
			pipeline.computeShader = &*shader;
			_copyDepth = device->createComputePipeline(pipeline);
		}

		void TearDown() override
		{
			scene.reset();	// before the renderer its components use
			renderer.reset();
			DeviceTest::TearDown();
		}

		Light& addSun(const Quat& rotation)
		{
			Node& node = scene->createNode("sun");
			node.addComponent<Transform>().setRotation(rotation);
			Light& light = node.addComponent<Light>();
			light.setSourceAngle(0.0f);	// a hard edge only asks for the page of the pixel
			return light;
		}

		// A cube, or a flat box.
		MeshComponent& addBox(const Vec3& position, const Vec3& size, const lattice::renderer::MeshData& data = lattice::renderer::makeCube())
		{
			Node& node = scene->createNode("box");
			node.addComponent<Transform>(position).setScale(size);
			return node.addComponent<MeshComponent>(renderer->createMesh(data), renderer->createStandardMaterial());
		}

		// Every texel of every page given has the depth of what the light meets first there: one of the boxes, or the
		// floor. all are the boxes of all the objects, even those without shadows: they set the range of the depths.
		void expectDepths(const std::vector<AABB>& boxes, const std::vector<AABB>& all)
		{
			ASSERT_FALSE(pages.empty());
			const float margin = lattice::geometry::DynamicBVH().margin();
			AABB bounds(Vec3(-100.0f - margin, -margin, -100.0f - margin), Vec3(100.0f + margin, margin, 100.0f + margin));
			for (const AABB& box : all)
				bounds.merge(AABB(box.min - Vec3(margin, margin, margin), box.max + Vec3(margin, margin, margin)));
			const lattice::renderer::Clipmap clipmap = lattice::renderer::makeClipmap(sun->direction(), cameraNode->transform()->worldPosition(), bounds, 500.0f);

			int wrong = 0;
			for (const auto& [page, entry] : pages) {
				const lattice::math::Mat4 toWorld = clipmap.levels[page.map].viewProjection.inverse();
				// What the light meets at a place of the map, in pages.
				const auto depthAt = [&](float x, float y) {
					const Vec3 start = toWorld.transformPoint(Vec3(x / 32.0f - 1.0f, 1.0f - y / 32.0f, 1.0f));
					const Vec3 along = toWorld.transformPoint(Vec3(x / 32.0f - 1.0f, 1.0f - y / 32.0f, 0.0f)) - start;
					const Vec3 floorHit = start - along * (start.y / along.y);
					float first = std::abs(floorHit.x) <= 100.0f && std::abs(floorHit.z) <= 100.0f ? -start.y / along.y : 1.0f;
					for (const AABB& box : boxes) {
						float enter = 0.0f;
						float leave = 1.0f;
						for (int axis = 0; axis < 3; ++axis) {
							if (std::abs(along[axis]) < 1e-3f) {
								if (start[axis] < box.min[axis] || start[axis] > box.max[axis])
									leave = -1.0f;
								continue;
							}
							const float a = (box.min[axis] - start[axis]) / along[axis];
							const float b = (box.max[axis] - start[axis]) / along[axis];
							enter = std::max(enter, std::min(a, b));
							leave = std::min(leave, std::max(a, b));
						}
						if (enter <= leave)
							first = std::min(first, enter);
					}
					return 1.0f - first;
				};
				for (std::uint32_t row = 0; row < 128; ++row) {
					for (std::uint32_t column = 0; column < 128; ++column) {
						const float x = static_cast<float>(page.x) + (static_cast<float>(column) + 0.5f) / 128.0f;
						const float y = static_cast<float>(page.y) + (static_cast<float>(row) + 0.5f) / 128.0f;
						// At the edge of an object, this texel or its neighbour.
						float low = 1.0f;
						float high = 0.0f;
						for (const Vec3& shift : { Vec3(0, 0, 0), Vec3(-1, -1, 0), Vec3(1, -1, 0), Vec3(-1, 1, 0), Vec3(1, 1, 0) }) {
							const float depth = depthAt(x + shift.x * 0.1f / 128.0f, y + shift.y * 0.1f / 128.0f);
							low = std::min(low, depth);
							high = std::max(high, depth);
						}
						const float found = pool[((entry >> 8 & 0xFF) * 128 + row) * poolWidth + (entry & 0xFF) * 128 + column];
						if ((found < low - 1e-4f || found > high + 1e-4f) && ++wrong <= 5)
							ADD_FAILURE() << page << " texel " << column << ", " << row << ": " << found << " and not " << low << " to " << high;
					}
				}
			}
			EXPECT_EQ(wrong, 0);
		}

		// Draws one image, twice if asked in the same list, and reads the page table: pages holds the places. pool holds
		// the depths.
		void render(std::uint32_t size, int times = 1)
		{
			pages.clear();
			drawn.clear();
			scene->update(0.02f);
			renderer->updateBoxes(*scene);
			lattice::rhi::TextureDesc desc;
			desc.usage = TextureUsage::RenderTarget;
			desc.format = Format::RGBA8UnormSrgb;
			desc.width = size;
			desc.height = size;
			const TextureHandle target = device->createTexture(desc);
			desc.usage = TextureUsage::DepthTarget;
			desc.format = Format::D32Float;
			const TextureHandle depth = device->createTexture(desc);

			device->beginFrame();
			list->begin();
			for (int i = 0; i < times; ++i)
				renderer->render(*list, { target, depth, size, size });
			ReadbackHandle readback;
			ReadbackHandle depths;
			TextureHandle copy;
			const TextureHandle poolTexture = renderer->shadowPool();
			const BufferHandle table = renderer->shadowPageTable();
			hasTable = !table.isNull();
			if (hasTable) {
				list->barrier(table, ResourceState::ShaderRead, ResourceState::CopySource);
				readback = list->readBuffer(table, 0, kMaxSunMaps * kPagesPerMap * 4);
				list->barrier(table, ResourceState::CopySource, ResourceState::ShaderRead);

				desc.usage = TextureUsage::Storage;
				desc.format = Format::R32Float;
				desc.width = desc.height = renderer->shadowSettings().poolSize;
				copy = device->createTexture(desc);
				list->barrier(poolTexture, ResourceState::DepthWrite, ResourceState::ShaderRead);
				list->barrier(copy, ResourceState::ShaderRead, ResourceState::ShaderWrite);
				list->setComputePipeline(_copyDepth);
				list->setTexture(0, poolTexture);
				list->setStorageTexture(0, copy);
				list->dispatch(desc.width / 8, desc.height / 8);
				list->barrier(copy, ResourceState::ShaderWrite, ResourceState::CopySource);
				list->barrier(poolTexture, ResourceState::ShaderRead, ResourceState::DepthWrite);
				depths = list->readTexture(copy);
			}
			EXPECT_EQ(poolTexture.isNull(), !hasTable);
			list->end();
			device->submit(*list);
			device->endFrame();
			device->waitIdle();
			device->destroy(target);
			device->destroy(depth);
			if (!hasTable)
				return;
			device->destroy(copy);
			const auto poolData = device->takeReadback(depths);
			ASSERT_TRUE(poolData.has_value());
			poolWidth = poolData->width;
			pool.resize(static_cast<std::size_t>(poolData->width) * poolData->height);
			std::memcpy(pool.data(), poolData->pixels.data(), pool.size() * 4);

			const auto data = device->takeReadback(readback);
			ASSERT_TRUE(data.has_value());
			entries.resize(kMaxSunMaps * kPagesPerMap);
			std::memcpy(entries.data(), data->pixels.data(), entries.size() * 4);
			std::fill(entries.begin() + static_cast<std::ptrdiff_t>(usedPages), entries.end(), 0u);
			std::set<std::uint32_t> places;
			const std::uint32_t poolPages = renderer->shadowSettings().poolSize / 128;
			for (std::uint32_t i = 0; i < entries.size(); ++i) {
				if (entries[i] == 0)
					continue;
				EXPECT_EQ(entries[i] & ~(0xFFFFu | kPageToDraw), kPageGiven);
				EXPECT_LT(entries[i] & 0xFF, poolPages);
				EXPECT_LT((entries[i] >> 8) & 0xFF, poolPages);
				EXPECT_TRUE(places.insert(entries[i] & 0xFFFF).second) << "two pages at the same place";
				const std::uint32_t inMap = i % kPagesPerMap;
				const Page page{ i / kPagesPerMap, inMap % kClipmapPages, inMap / kClipmapPages };
				pages[page] = entries[i];
				if ((entries[i] & kPageToDraw) != 0)
					drawn.insert(page);
			}
		}

		// The pages [left, right) x [bottom, top) of map, counted from its centre, y up.
		static void add(std::set<Page>& expected, std::uint32_t map, int left, int right, int bottom, int top)
		{
			for (int y = bottom; y < top; ++y)
				for (int x = left; x < right; ++x)
					expected.insert({ map, static_cast<std::uint32_t>(32 + x), static_cast<std::uint32_t>(31 - y) });
		}

		void expectPages(const std::set<Page>& expected)
		{
			std::set<Page> found;
			for (const auto& [page, place] : pages)
				found.insert(page);
			EXPECT_EQ(found, expected);
		}

		std::vector<std::uint32_t> entries;	// the start of the page table
		std::size_t usedPages = kMaxSunMaps * kPagesPerMap;	// what is after was left by frames with more maps: nothing reads it
		std::map<Page, std::uint32_t> pages;
		std::set<Page> drawn;	// those of pages that the frame has drawn
		std::vector<float> pool;
		std::uint32_t poolWidth = 0;
		bool hasTable = false;
		std::unique_ptr<Renderer> renderer;
		std::unique_ptr<Scene> scene;
		Node* cameraNode = nullptr;
		Camera* camera = nullptr;
		Node* floor = nullptr;
		Light* sun = nullptr;
	private:
		lattice::rhi::ComputePipelineHandle _copyDepth;
	};
}

TEST_P(GpuShadowPages, APixelAsksForThePageOfItsSize)
{
	// Pixels of 4 m / 100 = 4 cm: level 5, with texels of 3.1 cm and pages of 4 m. It is centred on 0.
	render(100);
	std::set<Page> expected;
	add(expected, 5, -1, 1, -1, 1);
	add(expected, 7, -1, 1, -1, 1);	// the coarsest, with pages of 16 m
	expectPages(expected);

	// Pixels of 1 cm: level 3, with pages of 1 m. It is centred on (1, 1).
	render(400);
	expected.clear();
	add(expected, 3, -2, 2, -2, 2);
	add(expected, 7, -1, 1, -1, 1);
	expectPages(expected);	// and nothing is left of the previous frame
}

TEST_P(GpuShadowPages, TheMapFollowsTheCamera)
{
	cameraNode->transform()->setPosition(Vec3(21.0f, 2.0f, -39.0f));	// 20 and -40 pages of level 3 away
	render(400);
	std::set<Page> expected;
	add(expected, 3, -2, 2, -2, 2);
	// Level 7: from 20 to 24 and from -41 to -37, around the page corner (16, -32).
	add(expected, 7, 0, 1, -1, 0);
	expectPages(expected);
}

TEST_P(GpuShadowPages, AFinerMapThatIsTooSmallIsLeft)
{
	// A wall 100 m away seen through a telescope: its pixels have the size of level 4, which only reaches 63 m.
	cameraNode->transform()->setPosition(Vec3(0.0f, 0.0f, -100.0f));
	cameraNode->transform()->setRotation(Quat());
	camera->setFieldOfView(std::numbers::pi_v<float> / 180.0f);
	floor->transform()->setRotation(Quat::fromEuler(-kQuarterTurn, 0.0f, 0.0f));
	sun->node().transform()->setRotation(Quat::fromEuler(0.0f, kQuarterTurn, 0.0f));	// along the wall
	render(100);
	std::set<std::uint32_t> maps;
	for (const auto& [page, place] : pages)
		maps.insert(page.map);
	EXPECT_EQ(maps, (std::set<std::uint32_t>{ 5, 7 }));
}

TEST_P(GpuShadowPages, EachSunHasItsMaps)
{
	addSun(Quat::fromEuler(kQuarterTurn, 0.0f, 0.0f));
	render(100);
	std::set<Page> expected;
	for (const std::uint32_t first : { 0u, 8u }) {
		add(expected, first + 5, -1, 1, -1, 1);
		add(expected, first + 7, -1, 1, -1, 1);
	}
	expectPages(expected);
}

TEST_P(GpuShadowPages, NothingBeyondTheDistance)
{
	renderer->setShadowSettings({ .poolSize = 1024, .distance = 1.9f, .cache = false });
	render(100);
	EXPECT_TRUE(hasTable);
	EXPECT_TRUE(pages.empty());
	// More levels than by default, to go farther.
	renderer->setShadowSettings({ .poolSize = 1024, .distance = 1000.0f, .cache = false });
	render(100);
	std::set<Page> expected;
	add(expected, 5, -1, 1, -1, 1);
	add(expected, 8, -1, 1, -1, 1);
	expectPages(expected);
}

TEST_P(GpuShadowPages, NoTableWithoutALightThatCastsShadows)
{
	EXPECT_TRUE(sun->castsShadows());
	sun->setCastsShadows(false);
	render(100);
	EXPECT_FALSE(hasTable);
	sun->setCastsShadows(true);
	render(100);
	EXPECT_TRUE(hasTable);
	sun->setCastsShadows(false);
	render(100);
	EXPECT_FALSE(hasTable);
}

TEST_P(GpuShadowPages, WhenRoomRunsOutEverythingIsCoarser)
{
	// Pixels of 5.7 mm: 8 x 8 pages of level 2, and 4 of level 7. The pool has 64: level 3 is used instead.
	render(700);
	std::set<Page> expected;
	add(expected, 3, -2, 2, -2, 2);
	add(expected, 7, -1, 1, -1, 1);
	expectPages(expected);
	expectDepths({}, {});
	render(700);	// the CPU then knows
	EXPECT_EQ(renderer->stats().shadowPages, 20u);
	EXPECT_EQ(renderer->stats().shadowCoarser, 1u);

	renderer->setShadowSettings({ .poolSize = 2048, .cache = false });
	render(700);
	EXPECT_EQ(pages.size(), 68u);
	render(700);
	EXPECT_EQ(renderer->stats().shadowPages, 68u);
	EXPECT_EQ(renderer->stats().shadowCoarser, 0u);
	sun->setCastsShadows(false);
	render(700);
	EXPECT_EQ(renderer->stats().shadowPages, 0u);
}

TEST_P(GpuShadowPages, TheCoarserPagesAreThoseOfAnImageWithLargerPixels)
{
	// Pixels twice as large want the next level: with the small pool, the same pages must be found from those of the
	// finer level, wherever the centres of the maps are.
	sun->node().transform()->setRotation(Quat::fromEuler(1.2f, 0.4f, 0.0f));
	for (const Vec3& eye : { Vec3(1.0f, 2.0f, 1.0f), Vec3(-7.3f, 2.0f, 3.9f), Vec3(12.6f, 2.0f, -21.4f), Vec3(-33.1f, 2.0f, -40.7f) }) {
		cameraNode->transform()->setPosition(eye);
		renderer->setShadowSettings({ .poolSize = 2048, .cache = false });
		render(350);
		std::set<Page> expected;
		for (const auto& [page, place] : pages)
			expected.insert(page);
		renderer->setShadowSettings({ .poolSize = 1024, .cache = false });
		render(700);
		expectPages(expected);
		render(700);
		EXPECT_EQ(renderer->stats().shadowCoarser, 1u);
	}
}

TEST_P(GpuShadowPages, TheCoarsestLevelsAlwaysHaveAPlace)
{
	// 12 m above, each lamp wants its finest pages: even 4 levels coarser, there are more than the pool has. Each one
	// still has its coarsest page.
	constexpr std::uint32_t kLights = 14;
	const auto coarsest = [&] {
		std::set<std::uint32_t> faces;
		for (std::uint32_t face = 0; face < kLights * 6; ++face)
			if (entries[8 * kPagesPerMap + (face + 1) * lattice::renderer::kPagesPerLocalMap - 1] != 0)
				faces.insert(face);
		return faces;
	};
	std::vector<Light*> lights;
	for (std::uint32_t i = 0; i < kLights; ++i) {
		Node& node = scene->createNode("light");
		node.addComponent<Transform>(Vec3(0.35f + 0.1f * static_cast<float>(i), 12.0f, 1.0f));
		Light& light = node.addComponent<Light>(lattice::renderer::LightType::Point);
		light.setIntensity(100'000.0f);
		light.setRange(30.0f);
		light.setSourceRadius(0.0f);
		lights.push_back(&light);
	}
	renderer->setShadowSettings({ .poolSize = 4096, .cache = false });
	render(700);
	const std::set<std::uint32_t> expected = coarsest();
	EXPECT_EQ(expected.size(), kLights);	// the face below
	render(700);
	EXPECT_EQ(renderer->stats().shadowCoarser, 0u);

	for (const bool cache : { false, true }) {
		renderer->setShadowSettings({ .poolSize = 1024, .cache = cache });
		// The pool is first full of finer pages of a few lights.
		for (std::size_t i = 3; i < lights.size(); ++i)
			lights[i]->setCastsShadows(false);
		usedPages = 8 * kPagesPerMap + 3 * 6 * lattice::renderer::kPagesPerLocalMap;
		render(700);
		for (Light* light : lights)
			light->setCastsShadows(true);
		usedPages = 8 * kPagesPerMap + kLights * 6 * lattice::renderer::kPagesPerLocalMap;
		render(700);
		EXPECT_EQ(coarsest(), expected) << "cache " << cache;
		render(700);
		EXPECT_EQ(coarsest(), expected) << "cache " << cache;
		EXPECT_EQ(renderer->stats().shadowCoarser, 4u);
		EXPECT_EQ(renderer->stats().shadowPages, 64u);
	}
}

TEST_P(GpuShadowPages, TwoImagesInOneList)
{
	render(100, 2);
	EXPECT_EQ(pages.size(), 8u);
}

TEST_P(GpuShadowPages, TheSettingsAreKept)
{
	const ShadowSettings byDefault;
	EXPECT_EQ(byDefault.poolSize, 8192u);
	EXPECT_EQ(byDefault.distance, 500.0f);
	EXPECT_TRUE(byDefault.cache);
	EXPECT_EQ(renderer->shadowSettings().poolSize, 1024u);
}

// --- What is drawn in the pages ---

TEST_P(GpuShadowPages, AnObjectIsDrawnInEveryPageItTouches)
{
	// Over a corner of four pages of level 5.
	const Vec3 position(0.4f, 0.5f, 0.3f);
	addBox(position, Vec3(1.0f, 1.0f, 1.0f));
	const std::vector<AABB> box{ AABB::fromCenterHalfExtents(position, Vec3(0.5f, 0.5f, 0.5f)) };
	render(100);
	expectDepths(box, box);

	// And under a sun that is not vertical.
	sun->node().transform()->setRotation(Quat::fromEuler(0.9f, 0.6f, 0.0f));
	render(100);
	expectDepths(box, box);
}

TEST_P(GpuShadowPages, AnObjectBehindTheCameraIsDrawn)
{
	const Vec3 position(1.0f, 30.0f, 1.0f);
	addBox(position, Vec3(3.0f, 1.0f, 2.0f));
	const std::vector<AABB> box{ AABB::fromCenterHalfExtents(position, Vec3(1.5f, 0.5f, 1.0f)) };
	render(100);
	expectDepths(box, box);
}

TEST_P(GpuShadowPages, AnObjectThatCastsNoneIsNotDrawn)
{
	MeshComponent& object = addBox(Vec3(1.0f, 5.0f, 1.0f), Vec3(1.0f, 1.0f, 1.0f));
	const std::vector<AABB> box{ AABB::fromCenterHalfExtents(Vec3(1.0f, 5.0f, 1.0f), Vec3(0.5f, 0.5f, 0.5f)) };
	EXPECT_TRUE(object.castsShadows());
	object.setCastsShadows(false);
	render(100);
	expectDepths({}, box);
	object.setCastsShadows(true);
	render(100);
	expectDepths(box, box);
	object.setMaterial({});	// drawn with the checkerboard, which casts a shadow like any material
	render(100);
	expectDepths(box, box);
	object.setCastsShadows(false);
	// No object at all: the pages given are empty. The other places keep what an older frame drew there, and which
	// places are given depends on the order of the threads of the GPU.
	floor->getComponent<MeshComponent>()->setCastsShadows(false);
	render(100);
	ASSERT_FALSE(pages.empty());
	for (const auto& [page, entry] : pages) {
		int drawnTexels = 0;
		for (std::uint32_t row = 0; row < 128; ++row) {
			const auto first = pool.begin() + static_cast<std::ptrdiff_t>(((entry >> 8 & 0xFF) * 128 + row) * poolWidth + (entry & 0xFF) * 128);
			drawnTexels += static_cast<int>(128 - std::count(first, first + 128, 0.0f));
		}
		EXPECT_EQ(drawnTexels, 0) << page;
	}
}

TEST_P(GpuShadowPages, TheMeshesOfAnotherBlockAreDrawn)
{
	// Too many vertices for the block of the floor; only the first ones are used.
	lattice::renderer::MeshData large = lattice::renderer::makeCube();
	large.vertices.resize(524'289, large.vertices.front());
	addBox(Vec3(2.0f, 0.5f, 1.0f), Vec3(1.0f, 1.0f, 1.0f), large);
	addBox(Vec3(0.0f, 0.5f, 1.0f), Vec3(1.0f, 1.0f, 1.0f));
	const std::vector<AABB> boxes{ AABB::fromCenterHalfExtents(Vec3(2.0f, 0.5f, 1.0f), Vec3(0.5f, 0.5f, 0.5f)),
		AABB::fromCenterHalfExtents(Vec3(0.0f, 0.5f, 1.0f), Vec3(0.5f, 0.5f, 0.5f)) };
	render(100);
	expectDepths(boxes, boxes);
}

TEST_P(GpuShadowPages, TooManyObjectsAreAnError)
{
	renderer->setShadowSettings({ .poolSize = 2048, .cache = false });
	// 5000 objects over 68 pages: more than the 262 144 instances there can be. Their only triangle is flat: nothing
	// to draw, but their box is wide.
	lattice::renderer::MeshData flat;
	flat.vertices.resize(3);
	flat.vertices[1].position = Vec3(-10.0f, 0.0f, -10.0f);
	flat.vertices[2].position = Vec3(10.0f, 0.0f, 10.0f);
	flat.indices = { 0, 0, 0 };
	const auto mesh = renderer->createMesh(flat);
	const auto material = renderer->createStandardMaterial();
	for (int i = 0; i < 5000; ++i) {
		Node& node = scene->createNode("flat");
		node.addComponent<Transform>(Vec3(1.0f, 1.0f, 1.0f));
		node.addComponent<MeshComponent>(mesh, material);
	}
	render(700);
	render(700);	// the CPU then knows
	Logger::getInstance().flush();
	ASSERT_EQ(errors.size(), 1u);	// once
	EXPECT_NE(errors[0].find("only 262144 can be drawn"), std::string::npos) << errors[0];
	errors.clear();
	render(700);
}

// --- The pages kept from one frame to the next (section 7) ---

namespace {
	class GpuKeptShadowPages : public GpuShadowPages {
	protected:
		void SetUp() override
		{
			GpuShadowPages::SetUp();
			if (renderer != nullptr)
				renderer->setShadowSettings({ .poolSize = 1024 });
		}

		static AABB boxAt(const Vec3& position) { return AABB::fromCenterHalfExtents(position, Vec3(0.5f, 0.5f, 0.5f)); }
		[[nodiscard]] std::set<Page> given() const
		{
			std::set<Page> all;
			for (const auto& [page, place] : pages)
				all.insert(page);
			return all;
		}
	};
}

TEST_P(GpuKeptShadowPages, AStillSceneDrawsNothing)
{
	const Vec3 position(0.4f, 0.5f, 0.3f);
	addBox(position, Vec3(1.0f, 1.0f, 1.0f));
	render(100);
	const std::set<Page> first = given();
	EXPECT_FALSE(first.empty());
	EXPECT_EQ(drawn, first);
	for (int i = 0; i < 3; ++i) {
		render(100);
		EXPECT_TRUE(drawn.empty());
		EXPECT_EQ(given(), first);
		expectDepths({ boxAt(position) }, { boxAt(position) });
	}
	render(100, 2);	// twice in the same list
	EXPECT_TRUE(drawn.empty());
	expectDepths({ boxAt(position) }, { boxAt(position) });
}

TEST_P(GpuKeptShadowPages, WithoutTheCacheEverythingIsDrawn)
{
	renderer->setShadowSettings({ .poolSize = 1024, .cache = false });
	render(100);
	render(100);
	EXPECT_EQ(drawn.size(), 8u);
	EXPECT_EQ(pages.size(), 8u);
}

TEST_P(GpuKeptShadowPages, AnObjectThatMovesIsDrawnAgainWhereItWasAndIs)
{
	// Pages of 1 m, from -1 to 3. The box goes from one page to another, with two pages between them.
	const Vec3 from(-0.5f, 0.5f, -0.5f);
	const Vec3 to(2.5f, 0.5f, 2.5f);
	MeshComponent& box = addBox(from, Vec3(0.8f, 0.8f, 0.8f));
	const auto boxOf = [](const Vec3& position) { return AABB::fromCenterHalfExtents(position, Vec3(0.4f, 0.4f, 0.4f)); };
	render(400);
	box.node().transform()->setPosition(to);
	render(400);
	// The map is centred on (1, 1): two opposite corners of the 4 x 4 pages in view, at the same distance from its centre.
	std::vector<Page> fine;
	for (const Page& page : drawn)
		if (page.map == 3)
			fine.push_back(page);
	ASSERT_EQ(fine.size(), 2u);
	EXPECT_EQ(fine[0].x + fine[1].x, 63u);
	EXPECT_EQ(fine[0].y + fine[1].y, 63u);
	EXPECT_EQ(std::max(fine[0].x, fine[1].x) - std::min(fine[0].x, fine[1].x), 3u);
	expectDepths({ boxOf(to) }, { boxOf(from), boxOf(to) });
}

TEST_P(GpuKeptShadowPages, WhatAppearsOrDisappearsIsDrawnAgain)
{
	const Vec3 position(0.5f, 0.5f, 0.5f);
	// Higher than the rest, and far away: the depth of the maps does not depend on the box.
	const AABB tower = AABB::fromCenterHalfExtents(Vec3(50.0f, 5.0f, 50.0f), Vec3(0.5f, 5.0f, 0.5f));
	addBox(Vec3(50.0f, 5.0f, 50.0f), Vec3(1.0f, 10.0f, 1.0f));
	const auto expectSomeDrawn = [&](const std::vector<AABB>& boxes) {
		render(400);
		EXPECT_FALSE(drawn.empty());
		EXPECT_LT(drawn.size(), pages.size());
		expectDepths(boxes, { tower });
	};
	render(400);
	MeshComponent& box = addBox(position, Vec3(1.0f, 1.0f, 1.0f));
	expectSomeDrawn({ boxAt(position) });
	box.setCastsShadows(false);
	expectSomeDrawn({});
	box.setCastsShadows(true);
	expectSomeDrawn({ boxAt(position) });
	// Another mesh at the same place: half as large.
	box.setMesh(renderer->createMesh(lattice::renderer::makeCube(0.5f)));
	expectSomeDrawn({ AABB::fromCenterHalfExtents(position, Vec3(0.25f, 0.25f, 0.25f)) });
	box.node().setActive(false);
	expectSomeDrawn({});
}

TEST_P(GpuKeptShadowPages, TheCameraOnlyDrawsThePagesThatComeIn)
{
	const Vec3 position(2.5f, 0.5f, 1.5f);
	addBox(position, Vec3(1.0f, 1.0f, 1.0f));
	render(400);
	const std::set<Page> before = given();
	// One page to the right, then diagonally: the map moves, not what is in the pages.
	for (const Vec3& eye : { Vec3(2.0f, 2.0f, 1.0f), Vec3(3.0f, 2.0f, 2.0f), Vec3(2.0f, 2.0f, 0.0f) }) {
		cameraNode->transform()->setPosition(eye);
		render(400);
		EXPECT_LT(drawn.size(), 10u) << eye;	// of 20: at most a row, a column, and those of the coarsest level
		expectDepths({ boxAt(position) }, { boxAt(position) });
	}
	// Back where it was: everything is still there.
	cameraNode->transform()->setPosition(Vec3(1.0f, 2.0f, 1.0f));
	render(400);
	EXPECT_TRUE(drawn.empty());
	for (const Page& page : before)
		EXPECT_TRUE(pages.contains(page)) << page;
}

TEST_P(GpuKeptShadowPages, ALightThatTurnsLosesItsPages)
{
	const Vec3 position(0.4f, 0.5f, 0.3f);
	addBox(position, Vec3(1.0f, 1.0f, 1.0f));
	render(100);
	sun->node().transform()->setRotation(Quat::fromEuler(kQuarterTurn - 1e-4f, 0.0f, 0.0f));	// even by very little
	render(100);
	EXPECT_EQ(drawn, given());
	expectDepths({ boxAt(position) }, { boxAt(position) });
}

TEST_P(GpuKeptShadowPages, ALightKeepsItsPagesWhenAnotherOneGoes)
{
	Light& second = addSun(Quat::fromEuler(0.9f, 0.6f, 0.0f));
	render(100);
	EXPECT_GT(pages.size(), 8u);
	sun->setCastsShadows(false);	// the maps of the second one take its place in the table
	sun = &second;
	render(100);
	EXPECT_TRUE(drawn.empty());
	EXPECT_FALSE(pages.empty());
	expectDepths({}, {});
	// Two lights alike: the pages are not shared.
	addSun(Quat::fromEuler(0.9f, 0.6f, 0.0f));
	render(100);
	EXPECT_EQ(drawn.size(), pages.size() / 2);
	std::erase_if(pages, [](const auto& page) { return page.first.map >= 8; });	// expectDepths() knows one light
	expectDepths({}, {});
}

TEST_P(GpuKeptShadowPages, ThePagesUnusedForTheLongestTimeAreTakenFirst)
{
	// 20 pages at each place, and the pool has 64: the fourth place takes those of the first one.
	const std::vector<float> places{ 1.0f, 11.0f, 21.0f, 31.0f };
	for (const float x : places) {
		cameraNode->transform()->setPosition(Vec3(x, 2.0f, 1.0f));
		render(400);
		EXPECT_FALSE(drawn.empty());
	}
	EXPECT_EQ(pages.size(), 64u);	// full
	for (const float x : { 21.0f, 31.0f, 11.0f }) {
		cameraNode->transform()->setPosition(Vec3(x, 2.0f, 1.0f));
		render(400);
		EXPECT_TRUE(drawn.empty()) << x;
	}
	cameraNode->transform()->setPosition(Vec3(1.0f, 2.0f, 1.0f));
	render(400);
	EXPECT_FALSE(drawn.empty());
	expectDepths({}, {});
}

TEST_P(GpuKeptShadowPages, AnotherPoolStartsEmpty)
{
	render(100);
	renderer->setShadowSettings({ .poolSize = 2048 });
	render(100);
	EXPECT_EQ(drawn.size(), 8u);
	expectDepths({}, {});
	render(100);
	EXPECT_TRUE(drawn.empty());
}

TEST_P(GpuKeptShadowPages, AFrameNeverRunIsNotTrusted)
{
	const Vec3 position(0.4f, 0.5f, 0.3f);
	render(100);
	addBox(position, Vec3(1.0f, 1.0f, 1.0f));
	// The commands of this one are dropped.
	scene->update(0.02f);
	renderer->updateBoxes(*scene);
	lattice::rhi::TextureDesc desc;
	desc.usage = TextureUsage::RenderTarget;
	desc.format = Format::RGBA8UnormSrgb;
	desc.width = desc.height = 100;
	const TextureHandle target = device->createTexture(desc);
	desc.usage = TextureUsage::DepthTarget;
	desc.format = Format::D32Float;
	const TextureHandle depth = device->createTexture(desc);
	device->beginFrame();
	list->begin();
	renderer->render(*list, { target, depth, 100, 100 });
	list->end();
	device->endFrame();
	device->destroy(target);
	device->destroy(depth);

	render(100);
	EXPECT_EQ(drawn, given());
	expectDepths({ boxAt(position) }, { boxAt(position) });
}

TEST_P(GpuKeptShadowPages, PagesWithMissingObjectsAreDrawnAgain)
{
	// As in TooManyObjectsAreAnError.
	renderer->setShadowSettings({ .poolSize = 2048 });
	lattice::renderer::MeshData flat;
	flat.vertices.resize(3);
	flat.vertices[1].position = Vec3(-10.0f, 0.0f, -10.0f);
	flat.vertices[2].position = Vec3(10.0f, 0.0f, 10.0f);
	flat.indices = { 0, 0, 0 };
	const auto mesh = renderer->createMesh(flat);
	const auto material = renderer->createStandardMaterial();
	for (int i = 0; i < 5000; ++i) {
		Node& node = scene->createNode("flat");
		node.addComponent<Transform>(Vec3(1.0f, 1.0f, 1.0f));
		node.addComponent<MeshComponent>(mesh, material);
	}
	render(700);
	render(700);	// the CPU then knows
	EXPECT_EQ(drawn.size(), 68u);
	Logger::getInstance().flush();
	EXPECT_EQ(errors.size(), 1u);
	errors.clear();
}

TEST_P(GpuKeptShadowPages, AStillSceneDrawsNothingEvenWhenRoomRunsOut)
{
	render(700);
	EXPECT_EQ(pages.size(), 20u);
	render(700);
	EXPECT_TRUE(drawn.empty());
	expectDepths({}, {});
}

LATTICE_TEST_ON_EACH_BACKEND(GpuShadowPages);
LATTICE_TEST_ON_EACH_BACKEND(GpuKeptShadowPages);
