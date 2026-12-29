#include "Renderer/MeshComponent.h"

#include "Renderer/Renderer.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

namespace lattice::renderer {
	void MeshComponent::setMesh(MeshHandle mesh)
	{
		_mesh = mesh;
		_missingLogged = false;
		if (_renderer != nullptr)
			_renderer->updateBox(*this);
	}

	void MeshComponent::setMaterial(MaterialHandle material) noexcept
	{
		_material = material;
		_missingLogged = false;
	}

	void MeshComponent::onEnable()
	{
		if (_renderer != nullptr)
			return;
		_renderer = node().scene().system<Renderer>();
		if (_renderer != nullptr)
			_renderer->add(*this);
	}

	void MeshComponent::onDisable()
	{
		if (_renderer != nullptr)
			_renderer->remove(*this);
		_renderer = nullptr;
	}

	void MeshComponent::describe(scene::Fields& fields)
	{
		fields.add("castsShadows", castsShadows(), [this](bool value) { setCastsShadows(value); });
	}
}
