#pragma once

/// @file
/// Handles: what the user drags over the scene to move, turn and scale a node (ADR-0029, section 8).

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

#include "Math/Quaternion.h"
#include "Math/Vector.h"
#include "Scene/Fields.h"
#include "ViewportView.h"

namespace lattice::scene {
	class Transform;
}

namespace lattice::ui {
	class DrawList;
}

namespace lattice::editor {
	/// What the handles change.
	enum class HandleMode : std::uint8_t {
		Move,
		Turn,
		Scale
	};

	/// Red for x, green for y, blue for z. They always have the same size on the screen.
	///
	/// They change nothing by themselves: drag() gives the value that the user asks for.
	class Handles {
	public:
		/// One of the handles.
		enum class Part : std::uint8_t {
			X,
			Y,
			Z,
			All	///< the square in the middle: along the screen to move, the three axes at once to scale
		};

		[[nodiscard]] HandleMode mode() const noexcept { return _mode; }
		void setMode(HandleMode mode) noexcept { _mode = mode; }
		/// Whether they follow the axes of the node instead of the ones of the world. Scaling always does.
		[[nodiscard]] bool isLocal() const noexcept { return _isLocal; }
		void setLocal(bool isLocal) noexcept { _isLocal = isLocal; }

		/// Puts them on a node. While the user drags one, the axes stay as they were.
		/// @param transform null: there are none.
		void place(const scene::Transform* transform, const ViewportView& view);

		/// The handle that a pixel of the window touches.
		[[nodiscard]] std::optional<Part> partAt(const math::Vec2& pixel) const;
		/// Lights the handle under the mouse.
		void hover(const math::Vec2& pixel) { _lit = partAt(pixel); }
		/// Takes the handle under the mouse. @return false if there is none.
		bool press(const math::Vec2& pixel);
		[[nodiscard]] bool isDragging() const noexcept { return _dragged.has_value(); }
		/// The new value of field(), for the mouse where it is now.
		/// @pre isDragging().
		[[nodiscard]] scene::FieldValue drag(const math::Vec2& pixel);
		void release() noexcept { _dragged.reset(); }
		/// The field of the Transform that they change: "position", "rotation" or "scale".
		[[nodiscard]] std::string_view field() const noexcept;

		/// Where the end of a handle is in the window, or for Turn a point of its circle. Nothing if it is behind the camera.
		[[nodiscard]] std::optional<math::Vec2> grip(Part part) const;

		void draw(ui::DrawList& list) const;

	private:
		// A point of the circle around an axis.
		[[nodiscard]] math::Vec3 circle(std::size_t axis, float angle) const;
		// Whether the camera sees it: the half behind is hidden, or one would not know which side turns which way.
		[[nodiscard]] bool isInFront(const math::Vec3& point) const;

		HandleMode _mode{ HandleMode::Move };
		bool _isLocal{ false };
		std::optional<Part> _lit;
		std::optional<Part> _dragged;

		const scene::Transform* _transform{ nullptr };	// of this frame
		ViewportView _view;
		math::Vec3 _origin;
		std::array<math::Vec3, 3> _axes{};	// of length 1
		std::array<math::Vec3, 3> _sides{};	// at right angles to each one: where its circle starts
		float _length{ 1.0f };	// in metres

		// When the drag began.
		math::Vec2 _startMouse{};
		math::Vec3 _startPosition;	// in the world
		math::Quat _startRotation;	// in the world
		math::Vec3 _startScale;
		math::Vec3 _startGrip;		// the point of the world that the mouse took
		math::Vec2 _pull{};			// Turn: how the mouse goes for one radian; Scale: for twice the size
		float _angle{ 0.0f };		// Turn: where the circle was touched
	};
}
