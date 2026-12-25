#pragma once

/// @file
/// The virtual shadow maps: where they are, calculated on the CPU, and the structs their shaders read
/// (ADR-0024, section 3). A map is only numbers: no memory holds its texels, except those of the pages given.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "Geometry/AABB.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Renderer/Light.h"

namespace lattice::renderer {
	inline constexpr std::uint32_t kShadowPageSize = 128;	///< the side of a page, in texels
	inline constexpr std::uint32_t kClipmapPages = 64;		///< the side of a level of a clipmap, in pages
	inline constexpr float kClipmapFirstWidth = 8.0f;		///< the side of the first level, in metres
	inline constexpr std::uint32_t kMinClipmapLevels = 8;	///< the coarsest ones are needed when room runs out, even over a short distance
	inline constexpr std::uint32_t kMaxClipmapLevels = 16;

	/// One map of a directional light: 64 x 64 pages around the camera.
	struct ClipmapLevel {
		math::Mat4 viewProjection;		///< from the world to the map: x and y in [-1, 1], y up, and a reversed depth
		/// Its centre, seen by the light: a corner of a page, counted in pages of this level from the origin of the world.
		std::int32_t centerX{ 0 };
		std::int32_t centerY{ 0 };		///< y up
		float pageWidth{ 0.0f };		///< in metres
	};

	/// The maps of a directional light: each level is twice as wide as the one before.
	struct Clipmap {
		std::array<ClipmapLevel, kMaxClipmapLevels> levels{};
		std::uint32_t levelCount{ 0 };
		float sourceSize{ 0.0f };	///< of the light: DirectionalLightConstants::sourceSize. makeClipmap() leaves it at 0
		math::Vec3 direction{ 0.0f, 0.0f, 0.0f };	///< where the light shines
		float nearest{ 0.0f };		///< what the depth covers, along direction, from the origin of the world
		float farthest{ 0.0f };
	};

	/// How many levels it takes to reach distance from the camera, in metres and in every direction: from
	/// kMinClipmapLevels to kMaxClipmapLevels, which reach 129 km.
	[[nodiscard]] std::uint32_t clipmapLevelCount(float distance) noexcept;

	/// The maps of a directional light around eye. They move by whole pages: a texel always covers the same place, and the
	/// edges of the shadows do not crawl. Their depth covers scene, even what is far from eye along the light. It is
	/// rounded to a large step: an object that moves at the edge of the scene does not change it at each frame, which would
	/// lose every page (section 7).
	/// @param direction Where the light shines, of length 1.
	/// @param scene The box of all the objects; it can be empty.
	/// @param distance As in clipmapLevelCount().
	[[nodiscard]] Clipmap makeClipmap(const math::Vec3& direction, const math::Vec3& eye, const geometry::AABB& scene, float distance) noexcept;

	inline constexpr std::uint32_t kLocalMapPages = 32;		///< the side of a map of a point light or of a spot, in pages
	inline constexpr std::uint32_t kLocalMapLevels = 6;		///< each one has half the pages of the one before: 32, 16, 8, 4, 2, 1
	inline constexpr std::uint32_t kCubeFaces = 6;
	inline constexpr float kLocalNearPlane = 0.01f;			///< in metres: what is closer to the light casts no shadow

	/// A map of a point light or of a spot: what a camera in the light would see.
	struct LocalShadowMap {
		math::Mat4 viewProjection;	///< a perspective, with a reversed depth
		float width{ 0.0f };		///< of the view, in metres, 1 metre away from the light
	};

	/// The map of a spot, over its whole cone.
	/// @param direction Where it shines, of length 1.
	/// @param outerAngle As Light::outerAngle(): from its axis.
	[[nodiscard]] LocalShadowMap makeSpotMap(const math::Vec3& position, const math::Vec3& direction, float outerAngle, float range) noexcept;
	/// The maps of a point light, the faces of a cube, in the order of cubeFace().
	[[nodiscard]] std::array<LocalShadowMap, kCubeFaces> makePointMaps(const math::Vec3& position, float range) noexcept;
	/// The face that a direction from the light goes through: +X, -X, +Y, -Y, +Z, -Z. The same calculation as
	/// latticeCubeFace in Shaders/ShadowMaps.hlsli.
	[[nodiscard]] std::uint32_t cubeFace(const math::Vec3& direction) noexcept;

	// The following is the same, byte for byte, in Shaders/ShadowMaps.hlsli.

	inline constexpr std::uint32_t kPagesPerMap = kClipmapPages * kClipmapPages;
	inline constexpr std::uint32_t kPagesPerLocalMap = 1024 + 256 + 64 + 16 + 4 + 1;	///< of all its levels
	inline constexpr std::uint32_t kMaxSunMaps = Light::kMaxDirectional * kMaxClipmapLevels;	///< each level of a clipmap is a map
	inline constexpr std::uint32_t kMaxLocalMaps = 512;		///< of the points and the spots of a frame
	inline constexpr std::uint32_t kMaxShadowPages = kMaxSunMaps * kPagesPerMap + kMaxLocalMaps * kPagesPerLocalMap;

	// An element of the page table: 0 for a page without a place.
	inline constexpr std::uint32_t kPageGiven = 1u << 31;	///< its place: x in bits 0 to 7, y in bits 8 to 15, in pages of the pool
	inline constexpr std::uint32_t kPageAsked = 1u << 30;	///< between the passes only
	inline constexpr std::uint32_t kPageToDraw = 1u << 29;	///< given in this frame, or something changed in it: cleared, then drawn
	/// Between the passes only: bit 16 + n is set if the page is needed when everything is n levels coarser.
	inline constexpr std::uint32_t kPageNeededShift = 16;
	inline constexpr std::uint32_t kMaxShadowCoarser = 4;	///< how many levels coarser all the shadows can be when room runs out
	inline constexpr std::uint32_t kNoPreviousMap = 0xFFFFFFFFu;

	/// ShadowMap: a map, as the shaders read it. Its last fields say where its pages were in the page table of the
	/// previous frame: page (x, y) was at (x + shiftX, y + shiftY), outside of the map for those that come in.
	struct ShadowMapConstants {
		math::Mat4 viewProjection;
		float pageWidth{ 0.0f };		///< in metres; 1 metre away from the light for a point or a spot
		std::uint32_t firstPage{ 0 };	///< its place in the page table. The pages follow row by row, from the top left, then level by level
		std::uint32_t pages{ 0 };		///< its side, in pages
		std::uint32_t levelCount{ 0 };	///< 1 for a map of a directional light
		std::uint32_t previousFirstPage{ kNoPreviousMap };
		std::int32_t shiftX{ 0 };
		std::int32_t shiftY{ 0 };
		std::int32_t centerX{ 0 };		///< ClipmapLevel::centerX, to find a page in the next level; 0 for a point or a spot
		std::int32_t centerY{ 0 };
		std::uint32_t padding[3]{};
	};
	static_assert(sizeof(ShadowMapConstants) == 112);

	/// Links the levels of a clipmap to those of the previous frame, if they show the same thing: the same light, over the
	/// same depth. They can have moved with the camera.
	/// @param beforeFirstPage Where the first level of before was in the page table.
	/// @param maps Those of now, one per level.
	/// @return false if nothing can be kept: maps is not changed.
	bool linkClipmap(const Clipmap& now, const Clipmap& before, std::uint32_t beforeFirstPage, std::span<ShadowMapConstants> maps) noexcept;
	/// Links each map of a point or of a spot to one that was the same, to the last bit: whose light it was does not matter.
	/// @param before Those of the previous frame. Each one is linked once at most, and then loses its firstPage: two maps
	/// never share a page.
	void linkLocalMaps(std::span<ShadowMapConstants> maps, std::span<ShadowMapConstants> before) noexcept;

	/// ShadowLight: a point light or a spot, to find what it reaches.
	struct ShadowLightConstants {
		math::Vec3 position{ 0.0f, 0.0f, 0.0f };
		float range{ 0.0f };
		math::Vec3 direction{ 0.0f, 0.0f, 0.0f };	///< of a spot
		float cosOuter{ -2.0f };					///< -2 for a point light: every direction is inside
		std::uint32_t firstMap{ 0 };
		std::uint32_t mapCount{ 0 };				///< 1 or kCubeFaces
		float sourceRadius{ 0.0f };					///< Light::sourceRadius
		std::uint32_t padding{ 0 };
	};
	static_assert(sizeof(ShadowLightConstants) == 48);

	/// ShadowObject: an object that casts shadows, as the shaders read it.
	struct ShadowObjectConstants {
		math::Mat4 world;
		math::Vec3 boxMin{ 0.0f, 0.0f, 0.0f };	///< its box, in the world
		std::uint32_t indexCount{ 0 };			///< its mesh: see Mesh
		math::Vec3 boxMax{ 0.0f, 0.0f, 0.0f };
		std::uint32_t firstIndex{ 0 };
		std::int32_t baseVertex{ 0 };
		std::uint32_t block{ 0 };				///< the place of its ShadowBlock
		std::uint32_t firstDraw{ 0 };			///< where the draws of its block are; filled by ShadowPool
		std::uint32_t maxDraws{ 0 };			///< and how many there can be
		float radius{ 0.0f };					///< of a sphere around the centre of the box that contains the object
		std::uint32_t padding[3]{};
	};
	static_assert(sizeof(ShadowObjectConstants) == 128);

	/// ShadowChange: where something moved, appeared or disappeared. The pages it touches are drawn again.
	struct ShadowChange {
		math::Vec3 boxMin{ 0.0f, 0.0f, 0.0f };	///< in the world, as in ShadowObjectConstants
		float radius{ 0.0f };
		math::Vec3 boxMax{ 0.0f, 0.0f, 0.0f };
		std::uint32_t padding{ 0 };
	};
	static_assert(sizeof(ShadowChange) == 32);

	/// ShadowPlace: a place of the pool. A frame is ShadowPages::frame().
	struct ShadowPlace {
		std::uint32_t page{ 0 };		///< the element of the page table that has it
		std::uint32_t keptFrame{ 0 };	///< the last frame that page had it: if not this one, the place is free
		std::uint32_t askedFrame{ 0 };	///< the last frame that asked for that page
		std::uint32_t drawnFrame{ 0 };	///< the last frame that draws it
	};
	static_assert(sizeof(ShadowPlace) == 16);

	/// An instance to draw: an object in a page.
	struct ShadowInstance {
		math::Vec4 toX;				///< from the object to the page, times w: x from 0, on the left, to 1
		math::Vec4 toY;				///< y from 0, at the top, to 1
		math::Vec4 toZ;				///< the depth
		math::Vec4 toW;
		std::uint32_t place{ 0 };	///< of the page in the pool, as in the page table
		std::uint32_t padding[3]{};
	};
	static_assert(sizeof(ShadowInstance) == 80);

	/// cbuffer Settings of Shaders/LatticeShadowChoose.cs.hlsl.
	struct ShadowChooseConstants {
		std::uint32_t objectCount{ 0 };
		std::uint32_t mapCount{ 0 };
		std::uint32_t maxInstances{ 0 };
		std::uint32_t padding{ 0 };
	};
	static_assert(sizeof(ShadowChooseConstants) == 16);

	/// cbuffer Settings of Shaders/LatticeShadow.vs.hlsl.
	struct ShadowDrawConstants {
		std::uint32_t poolPages{ 0 };	///< the side of the pool, in pages
		std::uint32_t frame{ 0 };		///< for LatticeShadowClear.vs.hlsl only
		std::uint32_t padding[2]{};
	};

	/// cbuffer Settings of Shaders/LatticeShadowAsk.cs.hlsl.
	struct ShadowAskConstants {
		math::Mat4 clipToWorld;						///< the inverse of the one the depth was drawn with
		math::Vec3 eye{ 0.0f, 0.0f, 0.0f };
		float distance{ 0.0f };						///< ShadowSettings::distance, for the directional lights
		std::uint32_t width{ 0 };					///< of the depth, in pixels
		std::uint32_t height{ 0 };
		float pixelSize{ 0.0f };					///< the size of a pixel, in metres, 1 metre in front of the camera
		std::uint32_t clipmapCount{ 0 };
		std::uint32_t levelCount{ 0 };				///< of each clipmap. Their maps follow each other, from the finest
		std::uint32_t lightCount{ 0 };				///< points and spots
		std::uint32_t padding[2]{};
		math::Vec4 sourceSizes{ 0.0f, 0.0f, 0.0f, 0.0f };	///< Clipmap::sourceSize of each clipmap
	};
	static_assert(sizeof(ShadowAskConstants) == 128 && Light::kMaxDirectional == 4);

	// The counters, in uint32: see Shaders/ShadowGiving.hlsli.
	inline constexpr std::uint32_t kShadowCoarserCounter = 9;	///< how many levels coarser the shadows of the frame are
	inline constexpr std::uint32_t kShadowUsedCounter = 10;		///< the pages it needs then, at most as many as the pool has
	inline constexpr std::uint32_t kShadowAges = 65;			///< the places of the pool are sorted by age
	inline constexpr std::uint32_t kShadowCounters = 12 + 2 * kShadowAges;

	/// cbuffer Settings of the shaders that give the pages: Shaders/ShadowGiving.hlsli.
	struct ShadowGiveConstants {
		std::uint32_t pageCount{ 0 };		///< of all the maps
		std::uint32_t poolPages{ 0 };		///< the side of the pool, in pages
		std::uint32_t sunMapCount{ 0 };		///< the maps of the directional lights come first
		std::uint32_t mapCount{ 0 };
		std::uint32_t frame{ 0 };
		std::uint32_t previousFrame{ 0 };	///< the one that filled the previous page table
		std::uint32_t changeCount{ 0 };
		std::uint32_t isSorting{ 0 };		///< LatticeShadowSort: 0 to count the places of each age, 1 to sort them
		std::uint32_t sunLevelCount{ 0 };	///< the maps of each directional light
		std::uint32_t padding[3]{};
	};
	static_assert(sizeof(ShadowGiveConstants) == 48);
}
