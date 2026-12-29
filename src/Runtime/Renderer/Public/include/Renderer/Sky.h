#pragma once

/// @file
/// Sky: the component that gives a scene the sky of the Earth (ADR-0025, section 1).

#include "Math/Vector.h"
#include "Scene/Component.h"

namespace lattice::renderer {
	class Renderer;

	/// Fills the background with a sky computed from the air and the sun, in place of RenderTargets::clearColor.
	///
	/// The strongest directional Light of the scene is the sun: turn it to change the hour. Its intensity is then the one
	/// above the air, about 120 000 lux: the air makes it weaker, orange when it is low, and nothing is left below the
	/// horizon. Without a directional light, the sky is black.
	///
	/// The sky lights the objects too, and they reflect it, without the disc of the sun: that one is already a Light. It goes
	/// through walls: a closed room is lit by it. AmbientLight is added to it.
	///
	/// y = 0 is the ground, and one unit is one metre. The place of its node means nothing.
	///
	/// While its node is active, it is known by the Renderer of its scene (Scene::addSystem), if there is one. With
	/// several, the first one enabled is used, with a warning in the log.
	class Sky final : public scene::Component {
	public:
		/// @name Settings, which take effect at the next frame drawn
		/// @{

		/// How much dust is in the air: 1 by default, a clear day. 0 gives a very clear sky, 5 a white one around the sun.
		[[nodiscard]] float haze() const noexcept { return _haze; }
		/// @pre Finite, and not negative.
		void setHaze(float haze) noexcept;

		/// The colour of the planet, seen below the horizon; it lights the sky a little too. Linear, a grey of 0.3 by default.
		[[nodiscard]] const math::Vec3& groundColor() const noexcept { return _groundColor; }
		/// @pre Each value is from 0 to 1.
		void setGroundColor(const math::Vec3& color) noexcept;

		/// @}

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
		float _haze = 1.0f;
		math::Vec3 _groundColor{ 0.3f, 0.3f, 0.3f };
		Renderer* _renderer = nullptr;	// the one that knows it; null while disabled
	};
}
