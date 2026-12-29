#include "Renderer/Camera.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "LatticeAssert.h"
#include "Renderer/Exposure.h"
#include "Renderer/Renderer.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

namespace lattice::renderer {
	namespace {
		/// The near plane, or a place just before the far one if it is not in front of it.
		float nearBefore(float nearDistance, float farDistance)
		{
			return nearDistance < farDistance ? nearDistance : 0.99f * farDistance;
		}
	}

	void Camera::setFieldOfView(float radians) noexcept
	{
		LATTICE_ASSERT(radians > 0.0f && radians < std::numbers::pi_v<float>, Renderer, "Camera: the field of view must be in (0, pi) radians");
		_fieldOfView = radians;
	}

	void Camera::setClipPlanes(float nearDistance, float farDistance) noexcept
	{
		LATTICE_ASSERT(nearDistance > 0.0f && nearDistance < farDistance, Renderer, "Camera: the clip planes must satisfy 0 < near < far");
		_near = nearDistance;
		_far = farDistance;
	}

	void Camera::setExposure(float ev100) noexcept
	{
		LATTICE_ASSERT(std::isfinite(ev100), Renderer, "Camera: the exposure must be a finite number");
		_exposure = ev100;
	}

	float Camera::exposureFactor() const noexcept
	{
		// The luminance that saturates a sensor of ISO 100 is 1.2 * 2^EV100 cd/m2 (ISO 12232, with a
		// lens that lets 65 % of the light through): it becomes 1.
		return 1.0f / (1.2f * std::exp2(currentExposure()));
	}

	void Camera::setExposureMode(ExposureMode mode) noexcept
	{
		if (mode == _exposureMode)
			return;
		_exposureMode = mode;
		_adapted.reset();
		resetExposure();
	}

	void Camera::setExposureLimits(float minEv, float maxEv) noexcept
	{
		LATTICE_ASSERT(std::isfinite(minEv) && std::isfinite(maxEv) && minEv <= maxEv, Renderer, "Camera: the exposure limits must be finite, the lowest first");
		_minExposure = minEv;
		_maxExposure = maxEv;
	}

	void Camera::setExposureCompensation(float ev) noexcept
	{
		LATTICE_ASSERT(std::isfinite(ev), Renderer, "Camera: the exposure compensation must be a finite number");
		_compensation = ev;
	}

	void Camera::setExposureSpeed(float toBright, float toDark) noexcept
	{
		LATTICE_ASSERT(std::isfinite(toBright) && std::isfinite(toDark) && toBright > 0.0f && toDark > 0.0f, Renderer, "Camera: the exposure speeds must be finite and above 0");
		_speedToBright = toBright;
		_speedToDark = toDark;
	}

	void Camera::resetExposure() noexcept
	{
		// _adapted stays: without it, the image would flash until the next measure.
		_measured.reset();
		_adaptAtOnce = true;
		++_exposureVersion;
	}

	float Camera::currentExposure() const noexcept
	{
		if (_exposureMode == ExposureMode::Manual)
			return _exposure;
		return std::clamp(_adapted.value_or(_exposure), _minExposure, _maxExposure);
	}

	void Camera::adaptExposure(std::optional<float> measured, float seconds) noexcept
	{
		if (_exposureMode == ExposureMode::Manual)
			return;
		if (measured)
			_measured = measured;
		if (!_measured)
			return;

		// The limits are for the target: past them, coming back would take time and nothing would move.
		const float target = std::clamp(*_measured - _compensation, _minExposure, _maxExposure);
		_adapted = _adaptAtOnce ? target : approachExposure(currentExposure(), target, _speedToBright, _speedToDark, seconds);
		_adaptAtOnce = false;
	}

	void Camera::setRenderScale(float scale) noexcept
	{
		LATTICE_ASSERT(scale >= 0.5f && scale <= 1.0f, Renderer, "Camera: the render scale must be from 0.5 to 1");
		_renderScale = scale;
	}

	void Camera::setSharpness(float sharpness) noexcept
	{
		LATTICE_ASSERT(sharpness >= 0.0f && sharpness <= 1.0f, Renderer, "Camera: the sharpness must be from 0 to 1");
		_sharpness = sharpness;
	}

	math::Mat4 Camera::viewMatrix(float alpha) const
	{
		const scene::Transform* transform = node().transform();
		if (transform == nullptr)
			return math::Mat4{};
		// The inverse of translation * rotation. A rotation is inverted by its transpose.
		return math::Mat4(transform->renderRotation(alpha).toRotationMatrix().transposed())
			* math::Mat4::translation(-transform->renderMatrix(alpha)[3].xyz());
	}

	math::Mat4 Camera::projectionMatrix(float aspect) const noexcept
	{
		return math::Mat4::perspective(_fieldOfView, aspect, _near, _far);
	}

	void Camera::onEnable()
	{
		if (_renderer != nullptr)
			return;
		_renderer = node().scene().system<Renderer>();
		if (_renderer != nullptr)
			_renderer->add(*this);
	}

	void Camera::onDisable()
	{
		if (_renderer != nullptr)
			_renderer->remove(*this);
		_renderer = nullptr;
	}

	void Camera::describe(scene::Fields& fields)
	{
		fields.add("fieldOfView", fieldOfView(), [this](float value) { setFieldOfView(value); })
			.min(math::toRadians(1.0f)).max(math::toRadians(179.0f)).asAngle();
		// In the pairs below, the highest value is first: the lowest one stops at it.
		fields.add("farPlane", farPlane(), [this](float value) { setClipPlanes(nearBefore(nearPlane(), value), value); }).min(0.01f);
		fields.add("nearPlane", nearPlane(), [this](float value) { setClipPlanes(nearBefore(value, farPlane()), farPlane()); }).min(0.001f);

		fields.addChoice("exposureMode", exposureMode(), { "Manual", "Automatic" }, [this](ExposureMode value) { setExposureMode(value); });
		fields.add("exposure", exposure(), [this](float value) { setExposure(value); });
		fields.add("maxExposure", _maxExposure, [this](float value) { setExposureLimits(std::min(_minExposure, value), value); });
		fields.add("minExposure", _minExposure, [this](float value) { setExposureLimits(std::min(value, _maxExposure), _maxExposure); });
		fields.add("exposureCompensation", _compensation, [this](float value) { setExposureCompensation(value); });
		fields.add("exposureSpeedToBright", _speedToBright, [this](float value) { setExposureSpeed(value, _speedToDark); }).min(0.01f);
		fields.add("exposureSpeedToDark", _speedToDark, [this](float value) { setExposureSpeed(_speedToBright, value); }).min(0.01f);

		fields.addChoice("antiAliasing", antiAliasing(), { "None", "Temporal" }, [this](AntiAliasing value) { setAntiAliasing(value); });
		fields.add("renderScale", renderScale(), [this](float value) { setRenderScale(value); }).min(0.5f).max(1.0f);
		fields.add("sharpness", sharpness(), [this](float value) { setSharpness(value); }).min(0.0f).max(1.0f);
		fields.add("priority", priority(), [this](int value) { setPriority(value); });
	}
}
