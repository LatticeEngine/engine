#pragma once

/// @file
/// EditorCamera: the camera that shows a scene to the one who makes it (ADR-0029, section 8).

#include "Math/MathsGeneral.h"
#include "Math/Vector.h"
#include "Renderer/Camera.h"
#include "Scene/Scene.h"

namespace lattice::editor {
	/// Flies through the scene, as in the viewport of Unreal.
	///
	/// It has a scene of its own: the one being edited does not hold it, does not list it and does not save it.
	class EditorCamera {
	public:
		/// A few metres behind the middle of the scene, looking at it from a little above.
		EditorCamera();

		/// For Renderer::render.
		[[nodiscard]] renderer::Camera& camera() noexcept { return *_camera; }
		[[nodiscard]] const math::Vec3& position() const noexcept;
		/// Where it looks, as a vector of length 1.
		[[nodiscard]] math::Vec3 forward() const;

		/// Turns it as the mouse moves: to the right, and down.
		/// @param pixels how far the mouse went.
		void turn(const math::Vec2& pixels);
		/// Moves it, in metres: x to its right, y up in the world, z forwards.
		void move(const math::Vec3& distance);

		/// Goes where it sees all of a sphere, without turning.
		void show(const math::Vec3& center, float radius);

	private:
		static constexpr float kRadiansPerPixel = 0.004f;
		static constexpr float kHighest = math::toRadians(89.0f);	// looking straight up or down, right and left would lose their meaning

		void place();

		scene::Scene _scene;
		renderer::Camera* _camera;	// belongs to _scene
		float _yaw{ 0.0f };
		float _pitch{ math::toRadians(12.0f) };	// positive: down
	};
}
