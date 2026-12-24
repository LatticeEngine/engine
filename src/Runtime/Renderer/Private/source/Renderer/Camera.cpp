#include "Renderer/Camera.h"

#include <cmath>
#include <numbers>

#include "LatticeAssert.h"
#include "Renderer/Renderer.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

namespace lattice::renderer {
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
		return 1.0f / (1.2f * std::exp2(_exposure));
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
}
