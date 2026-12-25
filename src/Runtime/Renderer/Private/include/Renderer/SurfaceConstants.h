#pragma once

/// @file
/// The slots shared by the engine and the surfaces, and the constants of the engine, byte for byte as
/// in Shaders/SurfaceBefore.hlsli (ADR-0021, section 5).

#include <cstdint>

#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Renderer/Light.h"

namespace lattice::renderer {
	inline constexpr std::uint32_t kFrameSlot = 0;		///< b0: FrameConstants
	inline constexpr std::uint32_t kObjectSlot = 1;		///< b1: ObjectConstants
	inline constexpr std::uint32_t kLocalLightsSlot = 2;	///< b2: LocalLightsConstants
	inline constexpr std::uint32_t kMaterialSlot = 3;	///< b3: the values of the material
	inline constexpr std::uint32_t kSurfaceTextureSlots = 8;	///< t0 to t7 belong to the surface
	inline constexpr std::uint32_t kSurfaceSamplerSlots = 4;	///< s0 to s3 belong to the surface

	inline constexpr std::uint32_t kShadowPoolSlot = 8;		///< t8: the depths seen by the lights (ADR-0024, section 8)
	inline constexpr std::uint32_t kShadowTableSlot = 9;	///< t9: where each page is in the pool
	inline constexpr std::uint32_t kShadowMapsSlot = 10;	///< t10: ShadowMapConstants
	inline constexpr std::uint32_t kShadowCountersSlot = 11;	///< t11: how much coarser the shadows are, at kShadowCoarserCounter

	/// LatticeDirectionalLight.
	struct DirectionalLightConstants {
		math::Vec3 toLight{ 0.0f, 0.0f, 0.0f };		///< of length 1
		std::uint32_t firstShadowMap{ 0 };			///< its first map, at kShadowMapsSlot
		math::Vec3 illuminance{ 0.0f, 0.0f, 0.0f };	///< in lux, times the exposure
		std::uint32_t shadowMapCount{ 0 };			///< 0: it has no shadows
		float sourceSize{ 0.0f };					///< its radius seen from 1 metre: the tangent of half its angle
		float padding[3]{};
	};

	/// cbuffer LatticeFrame: set once per frame. The light is already multiplied by the exposure.
	struct FrameConstants {
		math::Mat4 viewProjection;						///< with the jitter of the temporal anti-aliasing
		math::Vec3 eye{ 0.0f, 0.0f, 0.0f };				///< the position of the camera
		float exposure{ 1.0f };							///< Camera::exposureFactor()
		math::Vec3 ambientSky{ 0.0f, 0.0f, 0.0f };		///< AmbientLight::sky, times the exposure
		std::uint32_t directionalLightCount{ 0 };
		math::Vec3 ambientGround{ 0.0f, 0.0f, 0.0f };	///< AmbientLight::ground, times the exposure
		float pixelSize{ 0.0f };						///< the size of a pixel, in metres, 1 metre in front of the camera
		DirectionalLightConstants directionalLights[Light::kMaxDirectional]{};
		math::Mat4 stillViewProjection;					///< without the jitter (ADR-0023)
		math::Mat4 previousViewProjection;				///< the one of the previous image, without its jitter
		float shadowDistance{ 0.0f };					///< ShadowSettings::distance
		std::uint32_t shadowSamples{ 0 };				///< ShadowSettings::samples
		std::uint32_t shadowTurn{ 0 };					///< changes the samples from an image to the next; always 0 without temporal anti-aliasing
		float padding{ 0.0f };
	};

	/// cbuffer LatticeObject: set once per object.
	struct ObjectConstants {
		math::Mat4 world;
		math::Mat4 normalMatrix;	///< the inverse transpose of world, up to a factor, for the normals
		math::Mat4 previousWorld;	///< world in the previous image
	};

	/// LatticeLocalLight: a point light, or a spot.
	struct LocalLightConstants {
		math::Vec3 position{ 0.0f, 0.0f, 0.0f };
		float inverseSquareRange{ 1.0f };
		math::Vec3 intensity{ 0.0f, 0.0f, 0.0f };	///< in candelas, times the exposure
		float coneScale{ 0.0f };					///< 0 for a point light
		math::Vec3 toLight{ 0.0f, 0.0f, 0.0f };		///< against the direction of a spot
		float coneOffset{ 1.0f };					///< 1 for a point light
		std::uint32_t firstShadowMap{ 0 };			///< its first map, at kShadowMapsSlot
		std::uint32_t shadowMapCount{ 0 };			///< 0: it has no shadows; 1 for a spot, 6 for a point light
		float sourceRadius{ 0.0f };					///< in metres
		std::uint32_t padding{ 0 };
	};

	/// cbuffer LatticeLocalLights: set for each object whose lights are not those of the one before.
	struct LocalLightsConstants {
		LocalLightConstants lights[Light::kMaxLocal]{};
		std::uint32_t count{ 0 };
		std::uint32_t padding[3]{};	///< a cbuffer is a multiple of 16 bytes
	};
	static_assert(sizeof(LocalLightsConstants) == 528);
	static_assert(sizeof(FrameConstants) == 448 && sizeof(ObjectConstants) == 192);
}
