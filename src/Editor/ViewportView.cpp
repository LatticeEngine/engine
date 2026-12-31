#include "ViewportView.h"

#include <algorithm>
#include <cmath>

#include "Renderer/Camera.h"
#include "Scene/Node.h"
#include "Scene/Transform.h"

namespace lattice::editor {
	using math::Vec2;
	using math::Vec3;

	ViewportView::ViewportView(const renderer::Camera& camera, const ui::Rect& place)
		: _place(place), _tangent(std::tan(camera.fieldOfView() / 2.0f))
	{
		const scene::Transform& transform = *camera.node().transform();
		const math::Quat rotation = transform.worldRotation();
		_eye = transform.worldPosition();
		_right = rotation * Vec3::UNIT_X;
		_up = rotation * Vec3::UNIT_Y;
		_forward = rotation * Vec3::UNIT_Z;
	}

	std::optional<Vec2> ViewportView::toScreen(const Vec3& point) const noexcept
	{
		const float distance = depth(point);
		if (distance < kNear * 0.99f)
			return {};
		const Vec3 offset = point - _eye;
		const float pixels = _place.height / (2.0f * _tangent * distance);	// of one metre, there
		return Vec2(_place.x + _place.width / 2.0f + offset.dotProduct(_right) * pixels,
			_place.y + _place.height / 2.0f - offset.dotProduct(_up) * pixels);
	}

	std::optional<ViewportView::Segment> ViewportView::toScreen(Vec3 from, Vec3 to) const noexcept
	{
		const float first = depth(from);
		const float second = depth(to);
		if (first < kNear && second < kNear)
			return {};
		if (first < kNear)
			from = from + (to - from) * ((kNear - first) / (second - first));
		else if (second < kNear)
			to = to + (from - to) * ((kNear - second) / (first - second));
		const std::optional<Vec2> a = toScreen(from);
		const std::optional<Vec2> b = toScreen(to);
		if (!a || !b)
			return {};
		return Segment{ *a, *b };
	}

	geometry::Ray ViewportView::rayAt(const Vec2& pixel) const noexcept
	{
		const float metres = 2.0f * _tangent / _place.height;	// of one pixel, one metre away
		const float x = (pixel.x - _place.x - _place.width / 2.0f) * metres;
		const float y = (_place.y + _place.height / 2.0f - pixel.y) * metres;
		return geometry::Ray(_eye, (_forward + _right * x + _up * y).normalisedCopy());
	}

	float ViewportView::metresPerPixel(const Vec3& point) const noexcept
	{
		return std::max(depth(point), kNear) * 2.0f * _tangent / _place.height;
	}
}
