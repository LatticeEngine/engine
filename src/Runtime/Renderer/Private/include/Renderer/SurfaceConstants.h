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

	/// LatticeDirectionalLight.
	struct DirectionalLightConstants {
		math::Vec3 toLight{ 0.0f, 0.0f, 0.0f };		///< of length 1
		float padding0{ 0.0f };
		math::Vec3 illuminance{ 0.0f, 0.0f, 0.0f };	///< in lux, times the exposure
		float padding1{ 0.0f };
	};

	/// cbuffer LatticeFrame: set once per frame. The light is already multiplied by the exposure.
	struct FrameConstants {
		math::Mat4 viewProjection;						///< with the jitter of the temporal anti-aliasing
		math::Vec3 eye{ 0.0f, 0.0f, 0.0f };				///< the position of the camera
		float exposure{ 1.0f };							///< Camera::exposureFactor()
		math::Vec3 ambientSky{ 0.0f, 0.0f, 0.0f };		///< AmbientLight::sky, times the exposure
		std::uint32_t directionalLightCount{ 0 };
		math::Vec3 ambientGround{ 0.0f, 0.0f, 0.0f };	///< AmbientLight::ground, times the exposure
		float padding{ 0.0f };
		DirectionalLightConstants directionalLights[Light::kMaxDirectional]{};
		math::Mat4 stillViewProjection;					///< without the jitter (ADR-0023)
		math::Mat4 previousViewProjection;				///< the one of the previous image, without its jitter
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
	};

	/// cbuffer LatticeLocalLights: set for each object whose lights are not those of the one before.
	struct LocalLightsConstants {
		LocalLightConstants lights[Light::kMaxLocal]{};
		std::uint32_t count{ 0 };
		std::uint32_t padding[3]{};	///< a cbuffer is a multiple of 16 bytes
	};
	static_assert(sizeof(LocalLightsConstants) == 400);
	static_assert(sizeof(FrameConstants) == 368 && sizeof(ObjectConstants) == 192);
}
