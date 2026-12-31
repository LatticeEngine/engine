#pragma once

/// @file
/// ViewportView: from the world to the pixels of the viewport, and back (ADR-0029, section 8).

#include <optional>

#include "Geometry/Ray.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "UI/Rect.h"

namespace lattice::renderer {
	class Camera;
}

namespace lattice::editor {
	/// What a camera sees in a place of the window, at one moment.
	class ViewportView {
	public:
		/// Sees nothing.
		ViewportView() = default;
		/// @param place in pixels of the window, not empty.
		ViewportView(const renderer::Camera& camera, const ui::Rect& place);

		/// Where a point of the world is in the window. It can be out of the place. Nothing if it is behind the camera.
		[[nodiscard]] std::optional<math::Vec2> toScreen(const math::Vec3& point) const noexcept;
		/// The two ends of what is in front of the camera. Nothing if it is all behind.
		struct Segment {
			math::Vec2 from;
			math::Vec2 to;
		};
		[[nodiscard]] std::optional<Segment> toScreen(math::Vec3 from, math::Vec3 to) const noexcept;
		/// What the user sees at a pixel of the window: from the camera to there.
		[[nodiscard]] geometry::Ray rayAt(const math::Vec2& pixel) const noexcept;
		/// How long one pixel is, at the distance of a point.
		[[nodiscard]] float metresPerPixel(const math::Vec3& point) const noexcept;

		[[nodiscard]] const math::Vec3& eye() const noexcept { return _eye; }
		[[nodiscard]] const math::Vec3& forward() const noexcept { return _forward; }

	private:
		static constexpr float kNear = 0.05f;	// in metres: closer, a point would be too far on the screen

		[[nodiscard]] float depth(const math::Vec3& point) const noexcept { return (point - _eye).dotProduct(_forward); }

		ui::Rect _place;
		math::Vec3 _eye;
		math::Vec3 _right{ 1.0f, 0.0f, 0.0f };
		math::Vec3 _up{ 0.0f, 1.0f, 0.0f };
		math::Vec3 _forward{ 0.0f, 0.0f, 1.0f };
		float _tangent{ 1.0f };	// of half the vertical field of view
	};
}
