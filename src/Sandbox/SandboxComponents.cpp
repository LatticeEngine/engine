#include "SandboxComponents.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "Math/Quaternion.h"
#include "Platform/Input.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

namespace sandbox {
	using lattice::math::Quat;
	using lattice::math::Vec3;
	using lattice::scene::Fields;
	using lattice::scene::Transform;

	namespace {
		constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
	}

	void Motion::onAttach()
	{
		node().transform()->setInterpolated(true);
	}

	void Motion::fixedUpdate(float fixedDeltaTime)
	{
		_angle = std::fmod(_angle + fixedDeltaTime / _period * kTurn, kTurn);
		move(*node().transform(), _angle);
	}

	void Motion::describe(Fields& fields)
	{
		fields.add("period", _period, [this](float value) { _period = value; }).min(kShortestPeriod);
		fields.add("angle", _angle, [this](float value) { _angle = value; }).min(0.0f).max(kTurn).asAngle();
	}

	void Spin::move(Transform& transform, float angle)
	{
		transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, angle));
	}

	void Roll::move(Transform& transform, float angle)
	{
		transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_X, angle));
	}

	void GoAround::move(Transform& transform, float angle)
	{
		transform.setPosition(_center + Vec3(std::cos(angle) * _radiusX, 0.0f, std::sin(angle) * _radiusZ));
	}

	void GoAround::describe(Fields& fields)
	{
		Motion::describe(fields);
		fields.add("center", _center, [this](const Vec3& value) { _center = value; });
		fields.add("radiusX", _radiusX, [this](float value) { _radiusX = value; }).min(0.0f);
		fields.add("radiusZ", _radiusZ, [this](float value) { _radiusZ = value; }).min(0.0f);
	}

	void Drive::move(Transform& transform, float angle)
	{
		transform.setPosition(Vec3(std::cos(angle), 0.0f, std::sin(angle)) * _radius);
		transform.setRotation(Quat::fromAxisAngle(Vec3::UNIT_Y, -angle));
	}

	void Drive::describe(Fields& fields)
	{
		Motion::describe(fields);
		fields.add("radius", _radius, [this](float value) { _radius = value; }).min(0.0f);
	}

	void Sweep::move(Transform& transform, float angle)
	{
		transform.setRotation(Quat::fromEuler(_pitch, _yaw + std::sin(angle) * _width, 0.0f));
	}

	void Sweep::describe(Fields& fields)
	{
		Motion::describe(fields);
		fields.add("pitch", _pitch, [this](float value) { _pitch = value; }).min(-kTurn).max(kTurn).asAngle();
		fields.add("yaw", _yaw, [this](float value) { _yaw = value; }).min(-kTurn).max(kTurn).asAngle();
		fields.add("width", _width, [this](float value) { _width = value; }).min(0.0f).max(kTurn).asAngle();
	}

	void Orbit::onEnable()
	{
		_input = node().scene().system<lattice::platform::Input>();
	}

	void Orbit::update(float deltaTime)
	{
		if (_input != nullptr)
		{
			if (_input->isMouseButtonDown(lattice::platform::MouseButton::Left))
			{
				_byItself = false;
				_yaw += _input->mouseDelta().x * kRadiansPerPixel;
				_pitch += _input->mouseDelta().y * kRadiansPerPixel;
			}
			_distance *= std::pow(0.9f, _input->wheelDelta());
		}
		if (_byItself)
			_yaw += deltaTime * kTurn / kSecondsPerTurn;
		_yaw = std::fmod(_yaw, kTurn);
		_pitch = std::clamp(_pitch, kLowest, kHighest);
		_distance = std::clamp(_distance, kClosest, kFarthest);

		const Quat rotation = Quat::fromEuler(_pitch, _yaw, 0.0f);
		const Vec3 forward = rotation.toRotationMatrix()[2];	// the image of +Z
		node().transform()->setRotation(rotation);
		node().transform()->setPosition(Vec3(0.0f, 0.5f, 0.0f) - forward * _distance);
	}

	void Orbit::describe(Fields& fields)
	{
		fields.add("yaw", _yaw, [this](float value) { _yaw = value; }).min(-kTurn).max(kTurn).asAngle();
		fields.add("pitch", _pitch, [this](float value) { _pitch = value; }).min(kLowest).max(kHighest).asAngle();
		fields.add("distance", _distance, [this](float value) { _distance = value; }).min(kClosest).max(kFarthest);
	}

	void registerComponents(lattice::scene::ComponentTypes& types)
	{
		types.add<Spin>("Spin");
		types.add<Roll>("Roll");
		types.add<GoAround>("GoAround");
		types.add<Drive>("Drive");
		types.add<Sweep>("Sweep");
		types.add<Orbit>("Orbit");
	}
}
