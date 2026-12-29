#include "Renderer/Sky.h"

#include <cmath>

#include "LatticeAssert.h"
#include "Renderer/Renderer.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

namespace lattice::renderer {
	void Sky::setHaze(float haze) noexcept
	{
		LATTICE_ASSERT(std::isfinite(haze) && haze >= 0.0f, Renderer, "Sky: the haze must be finite and not negative");
		_haze = haze;
	}

	void Sky::setGroundColor(const math::Vec3& color) noexcept
	{
		LATTICE_ASSERT(color.x >= 0.0f && color.x <= 1.0f && color.y >= 0.0f && color.y <= 1.0f && color.z >= 0.0f && color.z <= 1.0f,
			Renderer, "Sky: the color of the ground must be from 0 to 1");
		_groundColor = color;
	}

	void Sky::onEnable()
	{
		if (_renderer != nullptr)
			return;
		_renderer = node().scene().system<Renderer>();
		if (_renderer != nullptr)
			_renderer->add(*this);
	}

	void Sky::onDisable()
	{
		if (_renderer != nullptr)
			_renderer->remove(*this);
		_renderer = nullptr;
	}

	void Sky::describe(scene::Fields& fields)
	{
		fields.add("haze", haze(), [this](float value) { setHaze(value); }).min(0.0f);
		fields.add("groundColor", groundColor(), [this](const math::Vec3& value) { setGroundColor(value); }).asColor().max(1.0f);
	}
}
