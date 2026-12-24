#pragma once

/// @file
/// Camera: the component that says from where the scene is seen (ADR-0021).

#include <tuple>

#include "Math/MathsGeneral.h"
#include "Math/Matrix.h"
#include "Scene/Component.h"
#include "Scene/Transform.h"

namespace lattice::renderer {
	class Renderer;

	/// Shows the scene from its node, looking along the +Z axis of the node, +Y up (ADR-0007). The
	/// scale of the node is ignored.
	///
	/// While its node is active, it is known by the Renderer of its scene (Scene::addSystem), if there
	/// is one. With several cameras, the one with the highest priority is used; among equals, the one
	/// enabled first.
	class Camera final : public scene::Component {
	public:
		/// Added with it if the node has none.
		using Requires = std::tuple<scene::Transform>;

		/// @name Settings
		/// @{

		/// Vertical field of view, in radians; 60 degrees by default.
		[[nodiscard]] float fieldOfView() const noexcept { return _fieldOfView; }
		/// @pre `0 < radians < pi`.
		void setFieldOfView(float radians) noexcept;

		/// Nothing closer is drawn; 0.1 metre by default.
		[[nodiscard]] float nearPlane() const noexcept { return _near; }
		/// Nothing farther is drawn; 1000 metres by default.
		[[nodiscard]] float farPlane() const noexcept { return _far; }
		/// Both distances, in metres.
		/// @pre `0 < nearDistance < farDistance`.
		void setClipPlanes(float nearDistance, float farDistance) noexcept;

		/// How much light the camera lets in, in EV100, as on a real one: about 15 in full sun, 12 under
		/// clouds, 5 to 8 indoors, 0 at night. One more makes the image half as bright. 15 by default.
		[[nodiscard]] float exposure() const noexcept { return _exposure; }
		/// Any finite value; takes effect at the next frame drawn.
		void setExposure(float ev100) noexcept;
		/// What light is multiplied by to give a colour: 1 / (1.2 * 2^EV100).
		[[nodiscard]] float exposureFactor() const noexcept;

		/// The camera with the highest one is used; 0 by default.
		[[nodiscard]] int priority() const noexcept { return _priority; }
		/// Takes effect at the next frame drawn.
		void setPriority(int priority) noexcept { _priority = priority; }

		/// @}

		/// @name Matrices
		/// @{

		/// From the world to the space of the camera.
		/// @param alpha position between the last two fixed steps, if its Transform is interpolated.
		[[nodiscard]] math::Mat4 viewMatrix(float alpha = 1.0f) const;
		/// From the space of the camera to the screen.
		/// @param aspect width / height of the image.
		[[nodiscard]] math::Mat4 projectionMatrix(float aspect) const noexcept;

		/// @}

		/// @name Component
		/// @{

		/// Makes itself known by the Renderer of the scene.
		void onEnable() override;
		/// The Renderer forgets it.
		void onDisable() override;

		/// @}

	private:
		float _fieldOfView = math::toRadians(60.0f);
		float _near = 0.1f;
		float _far = 1000.0f;
		float _exposure = 15.0f;	// EV100
		int _priority = 0;
		Renderer* _renderer = nullptr;	// the one that knows it; null while disabled
	};
}
