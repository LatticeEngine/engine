#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <numbers>
#include <utility>
#include <vector>

#include "Geometry/AABB.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Renderer/Mesh.h"
#include "Renderer/ShadowChanges.h"
#include "Renderer/ShadowMaps.h"

// ADR-0024, section 3: where the maps of a directional light are. Numbers only, no GPU.

namespace {
	using lattice::geometry::AABB;
	using lattice::math::Vec3;
	using lattice::renderer::Clipmap;
	using lattice::renderer::ClipmapLevel;
	using lattice::renderer::clipmapLevelCount;
	using lattice::renderer::kMaxClipmapLevels;
	using lattice::renderer::makeClipmap;

	const AABB kScene(Vec3(-100.0f, -1.0f, -100.0f), Vec3(100.0f, 20.0f, 100.0f));
	const Vec3 kDown(0.0f, -1.0f, 0.0f);

	bool isInside(const ClipmapLevel& level, const Vec3& point)
	{
		const Vec3 place = level.viewProjection.transformPoint(point);
		return std::abs(place.x) <= 1.0f && std::abs(place.y) <= 1.0f;
	}
}

TEST(RendererClipmap, HasTheLevelsItsDistanceNeeds)
{
	EXPECT_EQ(clipmapLevelCount(1.0f), 8u);
	EXPECT_EQ(clipmapLevelCount(500.0f), 8u);
	EXPECT_EQ(clipmapLevelCount(504.0f), 8u);
	EXPECT_EQ(clipmapLevelCount(505.0f), 9u);
	EXPECT_EQ(clipmapLevelCount(1008.0f), 9u);
	EXPECT_EQ(clipmapLevelCount(1e9f), kMaxClipmapLevels);
}

TEST(RendererClipmap, EachLevelIsTwiceAsWide)
{
	const Clipmap clipmap = makeClipmap(kDown, Vec3(0.0f, 2.0f, 0.0f), kScene, 500.0f);
	ASSERT_EQ(clipmap.levelCount, 8u);
	float width = 0.125f;
	for (std::uint32_t i = 0; i < clipmap.levelCount; ++i, width *= 2.0f) {
		const ClipmapLevel& level = clipmap.levels[i];
		EXPECT_EQ(level.pageWidth, width);
		EXPECT_TRUE(isInside(level, Vec3(width * 31.9f, 0.0f, width * -31.9f)));
		EXPECT_FALSE(isInside(level, Vec3(width * 32.1f, 0.0f, 0.0f)));
	}
}

TEST(RendererClipmap, MovesByWholePages)
{
	const auto levelAt = [](float x) { return makeClipmap(kDown, Vec3(x, 2.0f, 0.0f), kScene, 500.0f).levels[3]; };
	const ClipmapLevel level = levelAt(0.0f);	// pages of 1 m
	// From -0.5 to 0.5 page: nothing moves, not even by a rounding error. The pages are as wide on both sides of 0.
	for (const float x : { -0.49f, -0.2f, 0.3f, 0.49f }) {
		EXPECT_EQ(levelAt(x).centerX, 0);
		EXPECT_EQ(levelAt(x).viewProjection, level.viewProjection);
	}
	EXPECT_EQ(levelAt(0.51f).centerX, 1);
	EXPECT_EQ(levelAt(-0.51f).centerX, -1);
	EXPECT_EQ(levelAt(-1234.4f).centerX, -1234);

	// A corner of a page stays one: the place of a point only changes by whole pages.
	const float before = level.viewProjection.transformPoint(Vec3(5.3f, 0.0f, 2.0f)).x * 32.0f;
	const float after = levelAt(7.4f).viewProjection.transformPoint(Vec3(5.3f, 0.0f, 2.0f)).x * 32.0f;
	EXPECT_NEAR(before - after, 7.0f, 1e-4f);
}

TEST(RendererClipmap, TheCameraStaysNearItsCentre)
{
	const Vec3 eye(37.3f, 12.1f, -81.7f);
	for (const Vec3& direction : { kDown, Vec3(0.0f, 1.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.3f, -0.8f, 0.5f).normalisedCopy() }) {
		const Clipmap clipmap = makeClipmap(direction, eye, kScene, 500.0f);
		for (std::uint32_t i = 0; i < clipmap.levelCount; ++i) {
			const Vec3 place = clipmap.levels[i].viewProjection.transformPoint(eye);
			EXPECT_LE(std::abs(place.x), 0.5f / 32.0f + 1e-4f);
			EXPECT_LE(std::abs(place.y), 0.5f / 32.0f + 1e-4f);
		}
	}
}

TEST(RendererClipmap, ItsDepthCoversTheWholeScene)
{
	// Even what is behind the camera. 1 is the closest to the light.
	const Vec3 direction = Vec3(0.3f, -0.8f, 0.5f).normalisedCopy();
	const Clipmap clipmap = makeClipmap(direction, Vec3(90.0f, 0.0f, 90.0f), kScene, 500.0f);
	for (const Vec3& corner : kScene.corners()) {
		const float depth = clipmap.levels[0].viewProjection.transformPoint(corner).z;
		EXPECT_GT(depth, 0.0f);
		EXPECT_LT(depth, 1.0f);
	}
	const float closer = clipmap.levels[0].viewProjection.transformPoint(Vec3(0.0f, 10.0f, 0.0f)).z;
	EXPECT_GT(closer, clipmap.levels[0].viewProjection.transformPoint(Vec3(0.0f, 0.0f, 0.0f)).z);
}

TEST(RendererClipmap, AFlatOrEmptySceneHasADepth)
{
	const AABB flat(Vec3(-10.0f, 5'000.0f, -10.0f), Vec3(10.0f, 5'000.0f, 10.0f));
	const float depth = makeClipmap(kDown, Vec3(0.0f, 0.0f, 0.0f), flat, 500.0f).levels[0].viewProjection.transformPoint(Vec3(0.0f, 5'000.0f, 0.0f)).z;
	EXPECT_NEAR(depth, 0.5f, 0.05f);
	const Vec3 place = makeClipmap(kDown, Vec3(0.0f, 0.0f, 0.0f), AABB(), 500.0f).levels[0].viewProjection.transformPoint(Vec3(1.0f, 0.0f, 0.0f));
	EXPECT_FLOAT_EQ(place.x, 0.25f);
	EXPECT_TRUE(std::isfinite(place.z));
}

// --- The points and the spots ---

namespace {
	using lattice::math::Vec4;
	using lattice::renderer::LocalShadowMap;
	using lattice::renderer::cubeFace;
	using lattice::renderer::makePointMaps;
	using lattice::renderer::makeSpotMap;

	Vec4 clipOf(const LocalShadowMap& map, const Vec3& point)
	{
		return map.viewProjection * Vec4(point.x, point.y, point.z, 1.0f);
	}
}

TEST(RendererLocalShadowMaps, TheFacesOfACubeCoverEveryDirection)
{
	const Vec3 position(3.0f, -2.0f, 5.0f);
	const auto maps = makePointMaps(position, 10.0f);
	EXPECT_FLOAT_EQ(maps[0].width, 2.0f);
	for (int x = -5; x <= 5; ++x) {
		for (int y = -5; y <= 5; ++y) {
			for (int z = -5; z <= 5; ++z) {
				const Vec3 path(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
				if (path.length() < 0.5f)
					continue;
				const std::uint32_t face = cubeFace(path);
				for (std::uint32_t i = 0; i < maps.size(); ++i) {
					const Vec4 clip = clipOf(maps[i], position + path);
					const bool isInside = clip.w > 0.0f && std::max(std::abs(clip.x), std::abs(clip.y)) <= clip.w * 1.0001f;
					if (i == face) {
						EXPECT_TRUE(isInside) << path << " face " << i;
						EXPECT_FLOAT_EQ(clip.w, std::max({ std::abs(path.x), std::abs(path.y), std::abs(path.z) }));
					}
					else if (isInside) {	// two faces only share their edge
						EXPECT_NEAR(std::max(std::abs(clip.x), std::abs(clip.y)), clip.w, 1e-3f) << path << " face " << i;
					}
				}
			}
		}
	}
}

TEST(RendererLocalShadowMaps, ASpotCoversItsCone)
{
	const float angle = 0.6f;
	const Vec3 position(1.0f, 4.0f, 2.0f);
	for (const Vec3& direction : { Vec3(0.0f, -1.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.3f, -0.5f, 0.7f).normalisedCopy() }) {
		const LocalShadowMap map = makeSpotMap(position, direction, angle, 10.0f);
		EXPECT_FLOAT_EQ(map.width, 2.0f * std::tan(angle));
		const Vec4 center = clipOf(map, position + direction * 5.0f);
		EXPECT_NEAR(center.x, 0.0f, 1e-5f);
		EXPECT_NEAR(center.y, 0.0f, 1e-5f);
		EXPECT_NEAR(center.w, 5.0f, 1e-5f);
		// All around the edge of the cone.
		const Vec3 side = direction.crossProduct(Vec3(0.7f, 0.1f, 0.7f)).normalisedCopy();
		const Vec3 other = direction.crossProduct(side);
		for (int i = 0; i < 16; ++i) {
			const float turn = static_cast<float>(i) * std::numbers::pi_v<float> / 8.0f;
			const Vec4 clip = clipOf(map, position + (direction * std::cos(angle) + (side * std::cos(turn) + other * std::sin(turn)) * std::sin(angle)) * 5.0f);
			EXPECT_NEAR(std::hypot(clip.x, clip.y), clip.w, 1e-4f);
		}
	}
}

TEST(RendererLocalShadowMaps, ItsDepthGoesFromTheLightToTheRange)
{
	const auto depthAt = [](const LocalShadowMap& map, float away) {
		const Vec4 clip = clipOf(map, Vec3(0.0f, 0.0f, away));
		return clip.z / clip.w;
	};
	const LocalShadowMap map = makeSpotMap(Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), 0.5f, 8.0f);
	EXPECT_NEAR(depthAt(map, 0.01f), 1.0f, 1e-4f);
	EXPECT_NEAR(depthAt(map, 8.0f), 0.0f, 1e-6f);
	EXPECT_GT(depthAt(map, 2.0f), depthAt(map, 2.001f));
	// A range shorter than the near plane.
	const LocalShadowMap tiny = makeSpotMap(Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), 0.5f, 0.005f);
	EXPECT_NEAR(depthAt(tiny, 0.005f), 0.0f, 1e-6f);
	EXPECT_NEAR(depthAt(tiny, 0.0025f), 1.0f, 1e-5f);
}

TEST(RendererLocalShadowMaps, FarFromTheOriginTheDirectionStaysExact)
{
	const Vec3 position(3000.0f, 100.0f, -2000.0f);
	const Vec3 direction = Vec3(0.3f, -0.5f, 0.7f).normalisedCopy();
	const Vec4 clip = clipOf(makeSpotMap(position, direction, 0.5f, 20.0f), position + direction * 10.0f);
	EXPECT_NEAR(clip.x / clip.w, 0.0f, 1e-4f);
	EXPECT_NEAR(clip.y / clip.w, 0.0f, 1e-4f);
}

// --- From one frame to the next (section 7) ---

namespace {
	using lattice::math::Mat4;
	using lattice::renderer::MeshHandle;
	using lattice::renderer::ShadowChange;
	using lattice::renderer::ShadowChanges;
	using lattice::renderer::ShadowMapConstants;
	using lattice::renderer::ShadowObjectConstants;
	using lattice::renderer::kNoPreviousMap;
	using lattice::renderer::linkClipmap;
	using lattice::renderer::linkLocalMaps;

	// What is in the middle of a page of a level, on a plane facing the light.
	Vec3 middleOf(const lattice::renderer::ClipmapLevel& level, int x, int y)
	{
		return level.viewProjection.inverse().transformPoint(Vec3((static_cast<float>(x) + 0.5f) / 32.0f - 1.0f, 1.0f - (static_cast<float>(y) + 0.5f) / 32.0f, 0.5f));
	}

	ShadowObjectConstants casterAt(const Vec3& position)
	{
		ShadowObjectConstants caster;
		caster.world = Mat4::translation(position);
		caster.boxMin = position - Vec3(1.0f, 1.0f, 1.0f);
		caster.boxMax = position + Vec3(1.0f, 1.0f, 1.0f);
		caster.radius = 1.5f;
		return caster;
	}
}

TEST(RendererClipmap, AnObjectAtTheEdgeOfTheSceneDoesNotChangeItsDepth)
{
	const Vec3 direction = Vec3(0.3f, -0.8f, 0.5f).normalisedCopy();
	int changes = 0;
	float previous = 0.0f;
	for (int i = 0; i < 100; ++i) {	// 1 m, by steps of 1 cm
		AABB scene = kScene;
		scene.merge(AABB(kScene.min, kScene.max + Vec3(0.0f, static_cast<float>(i) * 0.01f, 0.0f)));
		const Clipmap clipmap = makeClipmap(direction, Vec3(0.0f, 0.0f, 0.0f), scene, 500.0f);
		changes += i > 0 && clipmap.nearest != previous ? 1 : 0;
		previous = clipmap.nearest;
	}
	EXPECT_LE(changes, 1);
}

TEST(RendererClipmap, APageIsFoundWhereItWas)
{
	const Vec3 direction = Vec3(0.3f, -0.8f, 0.5f).normalisedCopy();
	const Clipmap before = makeClipmap(direction, Vec3(0.0f, 0.0f, 0.0f), kScene, 500.0f);
	const Clipmap now = makeClipmap(direction, Vec3(7.0f, 1.0f, 5.0f), kScene, 500.0f);
	std::vector<ShadowMapConstants> maps(now.levelCount);
	ASSERT_TRUE(linkClipmap(now, before, 1000, maps));
	bool hasMoved = false;
	for (std::uint32_t i = 0; i < now.levelCount; ++i) {
		EXPECT_EQ(maps[i].previousFirstPage, 1000 + i * lattice::renderer::kPagesPerMap);
		const Vec3 here = middleOf(now.levels[i], 20, 40);
		const Vec3 there = middleOf(before.levels[i], 20 + maps[i].shiftX, 40 + maps[i].shiftY);
		EXPECT_LT((here - there).length(), now.levels[i].pageWidth * 0.01f + 1e-4f) << "level " << i;
		hasMoved = hasMoved || (maps[i].shiftX != 0 && maps[i].shiftY != 0);
	}
	EXPECT_TRUE(hasMoved);
}

TEST(RendererClipmap, AnotherLightOrAnotherDepthKeepsNothing)
{
	const Vec3 direction = Vec3(0.3f, -0.8f, 0.5f).normalisedCopy();
	const Vec3 eye(0.0f, 0.0f, 0.0f);
	const Clipmap before = makeClipmap(direction, eye, kScene, 500.0f);
	AABB larger = kScene;
	larger.merge(AABB(Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 5'000.0f, 0.0f)));
	for (const Clipmap& now : { makeClipmap(Vec3(0.3001f, -0.8f, 0.5f).normalisedCopy(), eye, kScene, 500.0f), makeClipmap(direction, eye, larger, 500.0f),
		makeClipmap(direction, eye, kScene, 5'000.0f) }) {
		std::vector<ShadowMapConstants> maps(now.levelCount);
		EXPECT_FALSE(linkClipmap(now, before, 0, maps));
		EXPECT_EQ(maps[0].previousFirstPage, kNoPreviousMap);
	}
}

TEST(RendererLocalShadowMaps, AreFoundInAnyOrderButOnlyOnce)
{
	const auto mapAt = [](float x, std::uint32_t firstPage) {
		ShadowMapConstants map;
		map.viewProjection = makeSpotMap(Vec3(x, 0.0f, 0.0f), Vec3(0.0f, -1.0f, 0.0f), 0.5f, 10.0f).viewProjection;
		map.firstPage = firstPage;
		return map;
	};
	std::vector<ShadowMapConstants> before{ mapAt(1.0f, 10), mapAt(2.0f, 20), mapAt(3.0f, 30) };
	// The first one is gone, another one came, and the third one is there twice.
	std::vector<ShadowMapConstants> now{ mapAt(3.0f, 0), mapAt(2.0f, 0), mapAt(3.0f, 0), mapAt(4.0f, 0) };
	linkLocalMaps(now, before);
	EXPECT_EQ(now[0].previousFirstPage, 30u);
	EXPECT_EQ(now[1].previousFirstPage, 20u);
	EXPECT_EQ(now[2].previousFirstPage, kNoPreviousMap);
	EXPECT_EQ(now[3].previousFirstPage, kNoPreviousMap);
	linkLocalMaps(now, {});	// and nothing to look in
}

TEST(RendererShadowChanges, OnlyWhatIsDifferentIsListed)
{
	const int objects[3]{};
	const MeshHandle mesh{ 1, 1 };
	ShadowChanges changes;
	const auto frame = [&](std::initializer_list<std::pair<int, ShadowObjectConstants>> casters, MeshHandle used) {
		changes.begin();
		for (const auto& [index, caster] : casters)
			changes.add(&objects[index], used, caster);
		std::vector<float> places;	// the x of the centres
		for (const ShadowChange& change : changes.end()) {
			EXPECT_EQ(change.radius, 1.5f);
			places.push_back((change.boxMin.x + change.boxMax.x) * 0.5f);
		}
		std::sort(places.begin(), places.end());
		return places;
	};
	const auto at = [](float x) { return casterAt(Vec3(x, 0.0f, 0.0f)); };
	using Places = std::vector<float>;
	EXPECT_EQ(frame({ { 0, at(10.0f) }, { 1, at(20.0f) } }, mesh), (Places{ 10.0f, 20.0f }));	// both appear
	EXPECT_EQ(frame({ { 1, at(20.0f) }, { 0, at(10.0f) } }, mesh), Places{});					// the order does not matter
	EXPECT_EQ(frame({ { 0, at(11.0f) }, { 1, at(20.0f) } }, mesh), (Places{ 10.0f, 11.0f }));	// one moves
	EXPECT_EQ(frame({ { 0, at(11.0f) }, { 2, at(30.0f) } }, mesh), (Places{ 20.0f, 30.0f }));	// one goes, another one comes
	EXPECT_EQ(frame({ { 0, at(11.0f) }, { 2, at(30.0f) } }, MeshHandle{ 1, 2 }), (Places{ 11.0f, 11.0f, 30.0f, 30.0f }));
	EXPECT_EQ(frame({}, mesh), (Places{ 11.0f, 30.0f }));
	EXPECT_EQ(frame({}, mesh), Places{});
}

TEST(RendererShadowChanges, OtherHolesAreAChange)
{
	const int object = 0;
	const lattice::renderer::MaterialHandle leaf{ 1, 1 };
	const lattice::renderer::MaterialHandle fence{ 2, 1 };
	ShadowChanges changes;
	const auto frame = [&](lattice::renderer::MaterialHandle mask, std::uint64_t version) {
		changes.begin();
		changes.add(&object, MeshHandle{ 1, 1 }, casterAt(Vec3(10.0f, 0.0f, 0.0f)), mask, version);
		return changes.end().size();
	};
	EXPECT_EQ(frame({}, 0), 1u);	// it appears
	EXPECT_EQ(frame({}, 0), 0u);
	EXPECT_EQ(frame(leaf, 0), 2u);	// where it was, and where it is
	EXPECT_EQ(frame(leaf, 0), 0u);
	EXPECT_EQ(frame(leaf, 1), 2u);
	EXPECT_EQ(frame(fence, 1), 2u);
	EXPECT_EQ(frame(fence, 1), 0u);
	EXPECT_EQ(frame({}, 0), 2u);
}
