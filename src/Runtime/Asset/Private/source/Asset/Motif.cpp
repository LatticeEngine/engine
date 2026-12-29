#include "Asset/Motif.h"

#include "Renderer/MeshComponent.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

namespace lattice::asset {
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
			// Before the MeshComponents: components are destroyed from the last to the first, so the motif is
			// released after them.
			node.addComponent<MotifInstance>(shared_from_this());
			for (const Part& part : _meshes[source.mesh])
				node.addComponent<renderer::MeshComponent>(part.mesh, part.material);
		}
		return top;
	}
}
