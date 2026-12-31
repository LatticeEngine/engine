#include "Handles.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>

#include "Geometry/Ray.h"
#include "Math/Color.h"
#include "Math/Matrix.h"
#include "Scene/Node.h"
#include "Scene/Transform.h"
#include "UI/DrawList.h"

namespace lattice::editor {
	using math::Quat;
	using math::Vec2;
	using math::Vec3;
	using math::Vec4;

	namespace {
		constexpr float kPixels = 90.0f;	// the length of a handle
		constexpr float kReach = 8.0f;		// how far from a handle the mouse still touches it
		constexpr float kSquare = 6.0f;		// half the side of the square in the middle
		constexpr float kThickness = 3.0f;
		constexpr int kSides = 64;			// of a circle
		constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;

		const std::array<Vec4, 3> kColors{ math::srgbToLinear(Vec4(0.93f, 0.26f, 0.24f, 1.0f)), math::srgbToLinear(Vec4(0.40f, 0.80f, 0.25f, 1.0f)),
			math::srgbToLinear(Vec4(0.25f, 0.50f, 0.98f, 1.0f)) };
		const Vec4 kLit = math::srgbToLinear(Vec4(1.0f, 0.85f, 0.25f, 1.0f));
		const Vec4 kMiddle = math::srgbToLinear(Vec4(0.90f, 0.90f, 0.92f, 1.0f));

		float distanceToSegment(const Vec2& point, const Vec2& from, const Vec2& to)
		{
			const Vec2 along = to - from;
			const float squared = along.squaredLength();
			const float t = squared > 0.0f ? std::clamp((point - from).dotProduct(along) / squared, 0.0f, 1.0f) : 0.0f;
			return point.distance(from + along * t);
		}

		std::optional<Vec3> onPlane(const Vec3& origin, const Vec3& normal, const geometry::Ray& ray)
		{
			const float along = normal.dotProduct(ray.direction);
			if (std::abs(along) < 1e-4f)
				return {};
			const float distance = (origin - ray.origin).dotProduct(normal) / along;
			return distance > 0.0f ? std::optional(ray.at(distance)) : std::nullopt;
		}

		// The point of an axis under the mouse: in the plane that holds the axis and faces the camera. Nothing if the axis goes straight away
		// from the camera, or if the mouse is past the horizon.
		std::optional<Vec3> onAxis(const Vec3& origin, const Vec3& axis, const geometry::Ray& ray)
		{
			const Vec3 toCamera = ray.origin - origin;
			const Vec3 normal = toCamera - axis * toCamera.dotProduct(axis);
			if (normal.squaredLength() < 1e-3f * toCamera.squaredLength())
				return {};
			const std::optional<Vec3> point = onPlane(origin, normal.normalisedCopy(), ray);
			return point ? std::optional(origin + axis * (*point - origin).dotProduct(axis)) : std::nullopt;
		}

		// The transform that the local values start from. Null at the top of the scene.
		const scene::Transform* parentOf(const scene::Transform& transform)
		{
			const scene::Node* const parent = transform.node().parent();
			return parent != nullptr ? parent->transform() : nullptr;
		}
	}

	std::string_view Handles::field() const noexcept
	{
		switch (_mode)
		{
		case HandleMode::Move: return "position";
		case HandleMode::Turn: return "rotation";
		default: return "scale";
		}
	}

	void Handles::place(const scene::Transform* transform, const ViewportView& view)
	{
		_transform = transform;
		_view = view;
		if (transform == nullptr)
		{
			_dragged.reset();
			_lit.reset();
			return;
		}
		_origin = transform->worldPosition();
		_length = _view.metresPerPixel(_origin) * kPixels;
		if (_dragged)
			return;
		const Quat rotation = _isLocal || _mode == HandleMode::Scale ? transform->worldRotation() : Quat::IDENTITY;
		_axes = { rotation * Vec3::UNIT_X, rotation * Vec3::UNIT_Y, rotation * Vec3::UNIT_Z };
		_sides = { _axes[1], _axes[2], _axes[0] };
	}

	Vec3 Handles::circle(std::size_t axis, float angle) const
	{
		return _origin + (Quat::fromAxisAngle(_axes[axis], angle) * _sides[axis]) * _length;
	}

	bool Handles::isInFront(const Vec3& point) const
	{
		return (point - _origin).dotProduct(_view.eye() - _origin) >= -0.02f * _length * (_view.eye() - _origin).length();
	}

	std::optional<Handles::Part> Handles::partAt(const Vec2& pixel) const
	{
		if (_transform == nullptr)
			return {};
		const std::optional<Vec2> middle = _view.toScreen(_origin);
		if (!middle)
			return {};
		if (_mode != HandleMode::Turn && std::max(std::abs(pixel.x - middle->x), std::abs(pixel.y - middle->y)) <= kSquare + 2.0f)
			return Part::All;

		std::optional<Part> best;
		float closest = kReach;
		const auto test = [&](std::size_t axis, const Vec3& from, const Vec3& to) {
			const std::optional<ViewportView::Segment> segment = _view.toScreen(from, to);
			if (!segment)
				return;
			const float distance = distanceToSegment(pixel, segment->from, segment->to);
			if (distance >= closest)
				return;
			closest = distance;
			best = static_cast<Part>(axis);
		};
		for (std::size_t axis = 0; axis < 3; ++axis)
		{
			if (_mode != HandleMode::Turn)
			{
				test(axis, _origin, _origin + _axes[axis] * _length);
				continue;
			}
			for (int side = 0; side < kSides; ++side)
			{
				const Vec3 from = circle(axis, kTurn * static_cast<float>(side) / kSides);
				if (isInFront(from))
					test(axis, from, circle(axis, kTurn * static_cast<float>(side + 1) / kSides));
			}
		}
		return best;
	}

	bool Handles::press(const Vec2& pixel)
	{
		_dragged = partAt(pixel);
		_lit = _dragged;
		if (!_dragged)
			return false;

		_startMouse = pixel;
		_startPosition = _origin;
		_startRotation = _transform->worldRotation();
		_startScale = _transform->scale();
		_startGrip = _origin;
		const auto axis = static_cast<std::size_t>(*_dragged);
		const geometry::Ray ray = _view.rayAt(pixel);
		if (_mode == HandleMode::Move)
			_startGrip = (*_dragged == Part::All ? onPlane(_origin, _view.forward(), ray) : onAxis(_origin, _axes[axis], ray)).value_or(_origin);
		else if (_mode == HandleMode::Scale)
		{
			_pull = { kPixels, -kPixels };	// to the right or up
			if (*_dragged != Part::All)
				if (const auto line = _view.toScreen(_origin, _origin + _axes[axis] * _length))
					_pull = line->to - line->from;
		}
		else
		{
			// The point of the circle that was touched, and where the mouse must go from there to turn the right way.
			float closest = std::numeric_limits<float>::max();
			for (int side = 0; side < kSides; ++side)
			{
				const float angle = kTurn * static_cast<float>(side) / kSides;
				const Vec3 point = circle(axis, angle);
				const std::optional<Vec2> seen = _view.toScreen(point);
				if (!seen || !isInFront(point) || seen->distance(pixel) >= closest)
					continue;
				closest = seen->distance(pixel);
				_angle = angle;
			}
			constexpr float kSmall = 0.05f;
			if (const auto line = _view.toScreen(circle(axis, _angle - kSmall), circle(axis, _angle + kSmall)))
				_pull = (line->to - line->from) / (2.0f * kSmall);
		}
		// Seen from its end, a handle has no direction: it would jump.
		const float length = _pull.length();
		if (length < kPixels / 4.0f)
			_pull = length > 0.0f ? _pull * (kPixels / 4.0f / length) : Vec2(kPixels, 0.0f);
		return true;
	}

	scene::FieldValue Handles::drag(const Vec2& pixel)
	{
		const auto axis = static_cast<std::size_t>(*_dragged);
		const bool isAll = *_dragged == Part::All;
		const Vec2 moved = pixel - _startMouse;
		const float pulled = isAll ? (moved.x - moved.y) / (kPixels * 2.0f) : moved.dotProduct(_pull) / _pull.squaredLength();
		const scene::Transform* const parent = parentOf(*_transform);

		if (_mode == HandleMode::Scale)
		{
			const float factor = std::max(0.01f, 1.0f + pulled);	// never flat nor inside out
			Vec3 scale = _startScale;
			for (std::size_t i = 0; i < 3; ++i)
				if (isAll || i == axis)
					scale[i] *= factor;
			return scale;
		}
		if (_mode == HandleMode::Turn)
		{
			const Quat world = Quat::fromAxisAngle(_axes[axis], pulled) * _startRotation;
			return (parent != nullptr ? parent->worldRotation().conjugate() * world : world).normalisedCopy();
		}

		const geometry::Ray ray = _view.rayAt(pixel);
		const std::optional<Vec3> grip = isAll ? onPlane(_startPosition, _view.forward(), ray) : onAxis(_startPosition, _axes[axis], ray);
		if (!grip)
			return _transform->position();	// the mouse is past the horizon: it stays
		const Vec3 world = _startPosition + (*grip - _startGrip);
		if (parent == nullptr)
			return world;
		return (parent->worldMatrix().safeInverse(math::Mat4()) * Vec4(world, 1.0f)).xyz();
	}

	std::optional<Vec2> Handles::grip(Part part) const
	{
		if (_transform == nullptr)
			return {};
		const auto axis = static_cast<std::size_t>(part);
		if (part == Part::All)
			return _view.toScreen(_origin);
		if (_mode != HandleMode::Turn)
			return _view.toScreen(_origin + _axes[axis] * _length);
		// The closest to the camera, among those where another circle does not cross.
		std::optional<Vec2> best;
		float closest = std::numeric_limits<float>::max();
		for (int side = 0; side < kSides; ++side)
		{
			const Vec3 point = circle(axis, kTurn * static_cast<float>(side) / kSides);
			const std::optional<Vec2> pixel = _view.toScreen(point);
			const float distance = point.squaredDistance(_view.eye());
			if (!pixel || distance >= closest || partAt(*pixel) != part)
				continue;
			closest = distance;
			best = pixel;
		}
		return best;
	}

	void Handles::draw(ui::DrawList& list) const
	{
		if (_transform == nullptr)
			return;
		const std::optional<Part> lit = _dragged ? _dragged : _lit;
		const auto colorOf = [&lit](std::size_t axis) { return lit == static_cast<Part>(axis) ? kLit : kColors[axis]; };

		if (_mode == HandleMode::Turn)
		{
			for (std::size_t axis = 0; axis < 3; ++axis)
				for (int side = 0; side < kSides; ++side)
				{
					const Vec3 from = circle(axis, kTurn * static_cast<float>(side) / kSides);
					if (!isInFront(from))
						continue;
					if (const auto segment = _view.toScreen(from, circle(axis, kTurn * static_cast<float>(side + 1) / kSides)))
						list.addLine(segment->from, segment->to, kThickness, colorOf(axis));
				}
			return;
		}

		// The farthest one first.
		std::array<std::size_t, 3> order{ 0, 1, 2 };
		std::sort(order.begin(), order.end(), [this](std::size_t a, std::size_t b) { return _axes[a].dotProduct(_view.forward()) > _axes[b].dotProduct(_view.forward()); });
		for (const std::size_t axis : order)
		{
			const auto segment = _view.toScreen(_origin, _origin + _axes[axis] * _length);
			if (!segment)
				continue;
			const Vec4 color = colorOf(axis);
			list.addLine(segment->from, segment->to, kThickness, color);
			const Vec2 end = segment->to;
			const float length = segment->to.distance(segment->from);
			if (_mode == HandleMode::Scale)
				list.addRect({ end.x - 5.0f, end.y - 5.0f, 10.0f, 10.0f }, color);
			else if (length > 1.0f)
			{
				const Vec2 along = (segment->to - segment->from) / length;
				const Vec2 across(-along.y, along.x);
				list.addTriangle(end + along * 12.0f, end + across * 6.0f, end - across * 6.0f, color);
			}
		}
		if (const std::optional<Vec2> middle = _view.toScreen(_origin))
			list.addRect({ middle->x - kSquare, middle->y - kSquare, 2.0f * kSquare, 2.0f * kSquare }, lit == Part::All ? kLit : kMiddle);
	}
}
