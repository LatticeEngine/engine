#include "Renderer/ShadowMaps.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace lattice::renderer {
	namespace {
		// The side of a level, in metres.
		float widthOf(std::uint32_t level) noexcept
		{
			return std::ldexp(kClipmapFirstWidth, static_cast<int>(level));
		}

		// Any direction that is not the one of the light.
		math::Vec3 upFor(const math::Vec3& direction) noexcept
		{
			return std::abs(direction.y) > 0.99f ? math::Vec3(0.0f, 0.0f, 1.0f) : math::Vec3(0.0f, 1.0f, 0.0f);
		}

		// The view from the origin of the world.
		math::Mat4 viewAlong(const math::Vec3& direction) noexcept
		{
			return math::Mat4::lookAt(math::Vec3(0.0f, 0.0f, 0.0f), direction, upFor(direction));
		}

		LocalShadowMap makeLocalMap(const math::Vec3& position, const math::Vec3& direction, float halfAngle, float range) noexcept
		{
			LocalShadowMap map;
			// The direction does not go through the position, which would round it far from the origin.
			const math::Mat4 view = viewAlong(direction) * math::Mat4::translation(-position);
			map.viewProjection = math::Mat4::perspective(2.0f * halfAngle, 1.0f, std::min(kLocalNearPlane, range * 0.5f), range) * view;
			map.width = 2.0f * std::tan(halfAngle);
			return map;
		}
	}

	std::uint32_t clipmapLevelCount(float distance) noexcept
	{
		std::uint32_t count = kMinClipmapLevels;
		// The centre is up to half a page away from the camera.
		constexpr float kReach = 0.5f - 0.5f / static_cast<float>(kClipmapPages);
		while (count < kMaxClipmapLevels && widthOf(count - 1) * kReach < distance)
			++count;
		return count;
	}

	Clipmap makeClipmap(const math::Vec3& direction, const math::Vec3& eye, const geometry::AABB& scene, float distance) noexcept
	{
		// From the origin of the world, not from the camera: the pages do not move with it.
		const math::Mat4 view = viewAlong(direction);

		float nearest = 0.0f;
		float farthest = 1.0f;
		if (!scene.isEmpty()) {
			const geometry::AABB seen = scene.transformed(view);
			// A flat scene still has a depth, and rounding cuts nothing.
			const float margin = std::max(0.01f, 1e-5f * std::max(std::abs(seen.min.z), std::abs(seen.max.z)));
			nearest = seen.min.z - margin;
			farthest = seen.max.z + margin;
			// At most 2.5 times as long: a depth of 32 bits has plenty to spare.
			const float step = std::exp2(std::ceil(std::log2(farthest - nearest))) / 8.0f;
			nearest = std::floor(nearest / step) * step;
			farthest = std::ceil(farthest / step) * step;
		}

		const math::Vec3 center = view.transformPoint(eye);
		Clipmap clipmap;
		clipmap.levelCount = clipmapLevelCount(distance);
		clipmap.direction = direction;
		clipmap.nearest = nearest;
		clipmap.farthest = farthest;
		for (std::uint32_t i = 0; i < clipmap.levelCount; ++i) {
			ClipmapLevel& level = clipmap.levels[i];
			const float half = widthOf(i) * 0.5f;
			level.pageWidth = widthOf(i) / static_cast<float>(kClipmapPages);
			const float pageX = std::round(center.x / level.pageWidth);
			const float pageY = std::round(center.y / level.pageWidth);
			level.centerX = static_cast<std::int32_t>(pageX);
			level.centerY = static_cast<std::int32_t>(pageY);
			const float x = pageX * level.pageWidth;
			const float y = pageY * level.pageWidth;
			level.viewProjection = math::Mat4::orthographic(x - half, x + half, y - half, y + half, nearest, farthest) * view;
		}
		return clipmap;
	}

	LocalShadowMap makeSpotMap(const math::Vec3& position, const math::Vec3& direction, float outerAngle, float range) noexcept
	{
		return makeLocalMap(position, direction, outerAngle, range);
	}

	std::array<LocalShadowMap, kCubeFaces> makePointMaps(const math::Vec3& position, float range) noexcept
	{
		// Exactly a quarter of a turn: the faces touch each other, without a hole.
		constexpr float kHalfAngle = std::numbers::pi_v<float> / 4.0f;
		return {
			makeLocalMap(position, math::Vec3(1.0f, 0.0f, 0.0f), kHalfAngle, range),
			makeLocalMap(position, math::Vec3(-1.0f, 0.0f, 0.0f), kHalfAngle, range),
			makeLocalMap(position, math::Vec3(0.0f, 1.0f, 0.0f), kHalfAngle, range),
			makeLocalMap(position, math::Vec3(0.0f, -1.0f, 0.0f), kHalfAngle, range),
			makeLocalMap(position, math::Vec3(0.0f, 0.0f, 1.0f), kHalfAngle, range),
			makeLocalMap(position, math::Vec3(0.0f, 0.0f, -1.0f), kHalfAngle, range),
		};
	}

	std::uint32_t cubeFace(const math::Vec3& direction) noexcept
	{
		const math::Vec3 size(std::abs(direction.x), std::abs(direction.y), std::abs(direction.z));
		if (size.x >= size.y && size.x >= size.z)
			return direction.x >= 0.0f ? 0 : 1;
		if (size.y >= size.z)
			return direction.y >= 0.0f ? 2 : 3;
		return direction.z >= 0.0f ? 4 : 5;
	}

	bool linkClipmap(const Clipmap& now, const Clipmap& before, std::uint32_t beforeFirstPage, std::span<ShadowMapConstants> maps) noexcept
	{
		// Exact: under a tolerance, a light that turns slowly would leave its shadows behind.
		if (now.levelCount != before.levelCount || !(now.direction == before.direction) || now.nearest != before.nearest || now.farthest != before.farthest)
			return false;
		for (std::uint32_t i = 0; i < now.levelCount; ++i) {
			maps[i].previousFirstPage = beforeFirstPage + i * kPagesPerMap;
			maps[i].shiftX = now.levels[i].centerX - before.levels[i].centerX;
			maps[i].shiftY = before.levels[i].centerY - now.levels[i].centerY;	// the pages go down, the centre up
		}
		return true;
	}

	void linkLocalMaps(std::span<ShadowMapConstants> maps, std::span<ShadowMapConstants> before) noexcept
	{
		// The lights nearly always come in the same order: the search starts after the last map found.
		std::size_t next = 0;
		for (ShadowMapConstants& map : maps) {
			for (std::size_t i = 0; i < before.size(); ++i) {
				ShadowMapConstants& candidate = before[(next + i) % before.size()];
				if (candidate.firstPage == kNoPreviousMap || !(candidate.viewProjection == map.viewProjection))
					continue;
				map.previousFirstPage = candidate.firstPage;
				candidate.firstPage = kNoPreviousMap;
				next = (next + i + 1) % before.size();
				break;
			}
		}
	}
}
