#pragma once

/// @file
/// Light: the component that lights the scene (ADR-0021, section 7), and the ambient light.

#include <cstdint>
#include <tuple>

#include "Math/MathsGeneral.h"
#include "Math/Vector.h"
#include "Scene/Component.h"
#include "Scene/Transform.h"

namespace lattice::renderer {
	class Renderer;

	/// How a light spreads.
	enum class LightType : std::uint8_t {
		Directional = 0,	///< the same direction and strength everywhere: the sun
		Point = 1,			///< from a point, all around: a bulb
		Spot = 2,			///< from a point, in a cone: a torch
	};

	/// Lights the scene from its node. A directional light and a spot shine along the +Z axis of the node
	/// (ADR-0007). Its scale is ignored.
	///
	/// While its node is active, it is known by the Renderer of its scene (Scene::addSystem), if there
	/// is one.
	class Light final : public scene::Component {
	public:
		/// Added with it if the node has none.
		using Requires = std::tuple<scene::Transform>;

		/// The most directional lights that apply at once. Beyond that, the weakest are ignored, with a
		/// warning in the log.
		static constexpr std::uint32_t kMaxDirectional = 4;

		/// The most point and spot lights that apply to one object: the ones that give it the most light,
		/// estimated at the closest point of its box. The others are ignored for this object.
		static constexpr std::uint32_t kMaxLocal = 8;

		/// A white light, with the intensity of the sun at noon or of a bulb of 60 W.
		explicit Light(LightType type = LightType::Directional) noexcept
			: _type(type), _intensity(type == LightType::Directional ? 100'000.0f : 800.0f)
		{
		}

		/// @name Settings, which take effect at the next frame drawn
		/// @{

		/// Directional by default.
		[[nodiscard]] LightType type() const noexcept { return _type; }
		/// The intensity stays the same number, but is no longer in the same unit: set it too.
		void setType(LightType type) noexcept { _type = type; }

		/// For a directional light, in lux, on a surface that faces it: about 100 000 for the sun at noon,
		/// 400 at sunset, 0.2 for the moon. 100 000 by default, which suits the default exposure of a
		/// Camera. With a Sky, the strongest one is the sun, and this is its light above the air: about 120 000, at any
		/// hour.
		///
		/// For a point light or a spot, in lumens, as written on the box of a bulb: about 800 for 60 W,
		/// the default. In full sun, it cannot be seen: lower the exposure of the Camera to 5 to 8.
		[[nodiscard]] float intensity() const noexcept { return _intensity; }
		/// @pre Finite, and not negative.
		void setIntensity(float intensity) noexcept;

		/// Linear, as every colour of the engine: math::srgbToLinear converts one picked in an image
		/// editor. White by default. The intensity is multiplied by it.
		[[nodiscard]] const math::Vec3& color() const noexcept { return _color; }
		/// @pre Each value is finite, and not negative.
		void setColor(const math::Vec3& color) noexcept;

		/// How far a point light or a spot reaches, in metres; 10 by default. Its light decreases with the
		/// square of the distance, and is brought smoothly to 0 there. As short as possible: it then
		/// concerns fewer objects.
		[[nodiscard]] float range() const noexcept { return _range; }
		/// @pre Finite, and above 0.
		void setRange(float range) noexcept;

		/// The full strength of a spot is inside this angle, in radians from its axis; 20 degrees by default.
		[[nodiscard]] float innerAngle() const noexcept { return _innerAngle; }
		/// A spot gives nothing outside this angle, in radians from its axis; 30 degrees by default.
		[[nodiscard]] float outerAngle() const noexcept { return _outerAngle; }
		/// Both angles of a spot. They do not change the brightness at its centre.
		/// @pre `0 <= inner <= outer`, and `0 < outer < pi / 2`.
		void setAngles(float inner, float outer) noexcept;

		/// Whether the objects stop this light; true by default. Without it, the light goes through them, and costs
		/// less. An object around a point light, such as the glass of a bulb, must not cast shadows itself: see
		/// MeshComponent::setCastsShadows.
		///
		/// About 85 point lights, or 512 spots, can have shadows in the same image: the weakest lose theirs, with a
		/// warning in the log.
		[[nodiscard]] bool castsShadows() const noexcept { return _castsShadows; }
		void setCastsShadows(bool castsShadows) noexcept { _castsShadows = castsShadows; }

		/// The radius of a point light or of a spot, in metres; 0.03 by default, a bulb. The larger it is, the softer the
		/// edges of its shadows, and more so far from the object that casts them. It does not change its brightness. 0
		/// gives hard edges, and costs less.
		[[nodiscard]] float sourceRadius() const noexcept { return _sourceRadius; }
		/// @pre Finite, and not negative.
		void setSourceRadius(float radius) noexcept;
		/// The same for a directional light: how wide it is in the sky, from one side to the other, in radians. 0.53
		/// degree by default, the sun. What is more than 100 metres away from the point in the shadow makes edges as
		/// soft as at 100 metres.
		[[nodiscard]] float sourceAngle() const noexcept { return _sourceAngle; }
		/// @pre `0 <= angle < pi / 2`.
		void setSourceAngle(float angle) noexcept;

		/// @}

		/// Where it shines, of length 1: the +Z axis of its node. No meaning for a point light.
		/// @param alpha position between the last two fixed steps, if its Transform is interpolated.
		[[nodiscard]] math::Vec3 direction(float alpha = 1.0f) const;

		/// @name Component
		/// @{

		/// Makes itself known by the Renderer of the scene.
		void onEnable() override;
		/// The Renderer forgets it.
		void onDisable() override;
		/// All its settings.
		void describe(scene::Fields& fields) override;

		/// @}

	private:
		LightType _type;
		float _intensity;
		math::Vec3 _color{ 1.0f, 1.0f, 1.0f };
		float _range = 10.0f;
		float _innerAngle = math::toRadians(20.0f);
		float _outerAngle = math::toRadians(30.0f);
		bool _castsShadows = true;
		float _sourceRadius = 0.03f;
		float _sourceAngle = math::toRadians(0.53f);
		Renderer* _renderer = nullptr;	// the one that knows it; null while disabled
	};

	/// The light that comes from everywhere, scattered by the sky and the ground. In lux, one value per
	/// colour: about 20 000 for a clear sky at noon, a few hundred indoors. None by default: what no Light
	/// reaches is black.
	struct AmbientLight {
		math::Vec3 sky{ 0.0f, 0.0f, 0.0f };		///< on a surface facing up
		math::Vec3 ground{ 0.0f, 0.0f, 0.0f };	///< on a surface facing down; the others get a blend of both
	};
}
