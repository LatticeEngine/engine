#include "EditorCamera.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "Math/Quaternion.h"
#include "Scene/Node.h"
#include "Scene/Transform.h"

namespace lattice::editor {
	using math::Vec3;

	EditorCamera::EditorCamera()
	{
		scene::Node& node = _scene.createNode("editor camera");
		node.addComponent<scene::Transform>(Vec3(0.0f, 2.2f, -7.0f));
		_camera = &node.addComponent<renderer::Camera>();
		_camera->setExposureMode(renderer::ExposureMode::Automatic);	// a scene can be a room or a landscape
		place();
	}

	const Vec3& EditorCamera::position() const noexcept
	{
		return _camera->node().transform()->position();
	}

	Vec3 EditorCamera::forward() const
	{
		return _camera->node().transform()->rotation().toRotationMatrix()[2];	// the image of +Z
	}

	void EditorCamera::turn(const math::Vec2& pixels)
	{
		constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
		_yaw = std::fmod(_yaw + pixels.x * kRadiansPerPixel, kTurn);
		_pitch = std::clamp(_pitch + pixels.y * kRadiansPerPixel, -kHighest, kHighest);
		place();
	}

	void EditorCamera::move(const Vec3& distance)
	{
		scene::Transform& transform = *_camera->node().transform();
		const Vec3 right = transform.rotation().toRotationMatrix()[0];	// the image of +X
		transform.setPosition(transform.position() + right * distance.x + Vec3::UNIT_Y * distance.y + forward() * distance.z);
	}

	void EditorCamera::show(const Vec3& center, float radius)
	{
		const float distance = std::max(radius, 0.25f) / std::sin(_camera->fieldOfView() / 2.0f);
		_camera->node().transform()->setPosition(center - forward() * distance);
	}

	void EditorCamera::place()
	{
		_camera->node().transform()->setRotation(math::Quat::fromEuler(_pitch, _yaw, 0.0f));
	}
}
