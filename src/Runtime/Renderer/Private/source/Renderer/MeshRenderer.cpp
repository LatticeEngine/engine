#include "Renderer/MeshRenderer.h"

#include "Renderer/Renderer.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

namespace lattice::renderer {
	void MeshRenderer::setMesh(MeshHandle mesh)
	{
		_mesh = mesh;
		_missingLogged = false;
		if (_renderer != nullptr)
			_renderer->updateBox(*this);
	}

	void MeshRenderer::setMaterial(MaterialHandle material) noexcept
	{
		_material = material;
		_missingLogged = false;
	}

	void MeshRenderer::onEnable()
	{
		if (_renderer != nullptr)
			return;
		_renderer = node().scene().system<Renderer>();
		if (_renderer != nullptr)
			_renderer->add(*this);
	}

	void MeshRenderer::onDisable()
	{
		if (_renderer != nullptr)
			_renderer->remove(*this);
		_renderer = nullptr;
	}
}
