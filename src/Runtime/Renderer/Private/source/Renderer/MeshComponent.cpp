#include "Renderer/MeshComponent.h"

#include <utility>

#include "Renderer/AssetSource.h"
#include "Renderer/Renderer.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

namespace lattice::renderer {
	MeshComponent::MeshComponent(MeshAsset mesh, MaterialAsset material) noexcept :
		_mesh(mesh.mesh),
		_meshName(std::move(mesh.name)),
		_meshOwner(std::move(mesh.owner)),
		_material(material.material),
		_materialName(std::move(material.name)),
		_materialOwner(std::move(material.owner))
	{
	}

	void MeshComponent::setMesh(MeshHandle mesh)
	{
		_mesh = mesh;
		_meshName.clear();
		_meshOwner.reset();
		_missingLogged = false;
		if (_renderer != nullptr)
			_renderer->updateBox(*this);
	}

	void MeshComponent::setMaterial(MaterialHandle material) noexcept
	{
		_material = material;
		_materialName.clear();
		_materialOwner.reset();
		_missingLogged = false;
	}

	void MeshComponent::setMeshName(std::string name)
	{
		setMesh({});	// lets the old one go
		_meshName = std::move(name);
		if (_renderer == nullptr)	// not enabled: onEnable will find it
			return;
		findMesh();
		_renderer->updateBox(*this);
	}

	void MeshComponent::setMaterialName(std::string name)
	{
		setMaterial({});	// lets the old one go
		_materialName = std::move(name);
		if (_renderer == nullptr)	// not enabled: onEnable will find it
			return;
		findMaterial();
	}

	void MeshComponent::findMesh()
	{
		AssetSource* source = node().scene().system<AssetSource>();
		if (source == nullptr || _meshName.empty())
			return;
		MeshAsset found = source->findMesh(_meshName);
		_mesh = found.mesh;
		_meshOwner = std::move(found.owner);
	}

	void MeshComponent::findMaterial()
	{
		AssetSource* source = node().scene().system<AssetSource>();
		if (source == nullptr || _materialName.empty())
			return;
		MaterialAsset found = source->findMaterial(_materialName);
		_material = found.material;
		_materialOwner = std::move(found.owner);
	}

	void MeshComponent::onEnable()
	{
		if (_renderer != nullptr)
			return;
		_renderer = node().scene().system<Renderer>();
		if (_renderer == nullptr)
			return;
		if (_meshOwner == nullptr)	// not found yet
			findMesh();
		if (_materialOwner == nullptr)
			findMaterial();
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
		fields.add("mesh", meshName(), [this](const std::string& value) { setMeshName(value); }).asAsset(scene::FieldAsset::Mesh);
		fields.add("material", materialName(), [this](const std::string& value) { setMaterialName(value); }).asAsset(scene::FieldAsset::Material);
		fields.add("castsShadows", castsShadows(), [this](bool value) { setCastsShadows(value); });
	}
}
