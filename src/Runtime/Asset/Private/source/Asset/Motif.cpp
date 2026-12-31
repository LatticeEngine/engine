#include "Asset/Motif.h"

#include "Renderer/MeshComponent.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

namespace lattice::asset {
	renderer::MeshAsset Motif::mesh(std::string_view name) const
	{
		for (const std::vector<Part>& parts : _meshes)
			for (const Part& part : parts)
				if (part.name == name)
					return { _path + ":" + part.name, part.mesh, shared_from_this() };
		return {};
	}

	std::vector<std::string> Motif::meshNames() const
	{
		std::vector<std::string> names;
		for (const std::vector<Part>& parts : _meshes)
			for (const Part& part : parts)
				names.push_back(part.name);
		return names;
	}

	std::vector<std::string> Motif::materialNames() const
	{
		std::vector<std::string> names;
		for (const NamedMaterial& material : _materials)
			names.push_back(material.name);
		return names;
	}

	renderer::MaterialAsset Motif::material(std::string_view name) const
	{
		for (const NamedMaterial& material : _materials)
			if (material.name == name)
				return { _path + ":" + material.name, material.material, shared_from_this() };
		return {};
	}

	scene::Node& Motif::instantiate(scene::Scene& scene) const
	{
		return instantiate(scene, scene.root());
	}

	scene::Node& Motif::instantiate(scene::Scene& scene, scene::Node& parent) const
	{
		scene::Node& top = scene.createNode(_name, parent);
		top.addComponent<scene::Transform>();

		// Parents come first: the one of each node already exists.
		std::vector<scene::Node*> created;
		created.reserve(_nodes.size());
		for (const MotifNode& source : _nodes) {
			scene::Node& node = scene.createNode(source.name, source.parent == kNoIndex ? top : *created[source.parent]);
			created.push_back(&node);
			node.addComponent<scene::Transform>(source.position, source.rotation, source.scale);
			if (source.mesh == kNoIndex)
				continue;
			for (const Part& part : _meshes[source.mesh])
			{
				renderer::MaterialAsset look;	// empty: the checkerboard
				if (part.material != kNoIndex)
					look = material(_materials[part.material].name);
				node.addComponent<renderer::MeshComponent>(mesh(part.name), look);
			}
		}
		return top;
	}
}
