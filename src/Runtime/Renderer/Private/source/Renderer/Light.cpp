#include "Renderer/Light.h"

#include <cmath>
#include <numbers>

#include "LatticeAssert.h"
#include "Renderer/Renderer.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

namespace lattice::renderer {
	void Light::setIntensity(float intensity) noexcept
	{
		LATTICE_ASSERT(std::isfinite(intensity) && intensity >= 0.0f, Renderer, "Light: the intensity must be finite and not negative");
		_intensity = intensity;
	}

	void Light::setColor(const math::Vec3& color) noexcept
	{
		LATTICE_ASSERT(std::isfinite(color.x) && std::isfinite(color.y) && std::isfinite(color.z)
			&& color.x >= 0.0f && color.y >= 0.0f && color.z >= 0.0f, Renderer, "Light: the color must be finite and not negative");
		_color = color;
	}

	void Light::setRange(float range) noexcept
	{
		LATTICE_ASSERT(std::isfinite(range) && range > 0.0f, Renderer, "Light: the range must be finite and above 0");
		_range = range;
	}

	void Light::setAngles(float inner, float outer) noexcept
	{
		LATTICE_ASSERT(inner >= 0.0f && inner <= outer && outer > 0.0f && outer < std::numbers::pi_v<float> / 2.0f, Renderer,
			"Light: the angles must satisfy 0 <= inner <= outer, and 0 < outer < pi / 2");
		_innerAngle = inner;
		_outerAngle = outer;
	}

	void Light::setSourceRadius(float radius) noexcept
	{
		LATTICE_ASSERT(std::isfinite(radius) && radius >= 0.0f, Renderer, "Light: the radius of the source must be finite and not negative");
		_sourceRadius = radius;
	}

	void Light::setSourceAngle(float angle) noexcept
	{
		LATTICE_ASSERT(angle >= 0.0f && angle < std::numbers::pi_v<float> / 2.0f, Renderer, "Light: the angle of the source must satisfy 0 <= angle < pi / 2");
		_sourceAngle = angle;
	}

	math::Vec3 Light::direction(float alpha) const
	{
		const scene::Transform* transform = node().transform();
		if (transform == nullptr)
			return math::Vec3(0.0f, 0.0f, 1.0f);
		return transform->renderRotation(alpha).toRotationMatrix()[2];	// the image of +Z
	}

	void Light::onEnable()
	{
		if (_renderer != nullptr)
			return;
		_renderer = node().scene().system<Renderer>();
		if (_renderer != nullptr)
			_renderer->add(*this);
	}

	void Light::onDisable()
	{
		if (_renderer != nullptr)
			_renderer->remove(*this);
		_renderer = nullptr;
	}
}
