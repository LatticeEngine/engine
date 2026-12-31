#pragma once

/// @file
/// From a scene that runs to what its .lscene file holds, and back (ADR-0029, section 5).

#include <utility>
#include <vector>

#include "Asset/SceneFile.h"
#include "Scene/Component.h"

namespace lattice::scene {
	class ComponentTypes;
	class Node;
	class Scene;
}

namespace lattice::asset {
	/// Takes the place of a component whose type is not known, as one of a game that is not loaded. It does nothing, and keeps
	/// what the file said: saving the scene writes it back.
	class UnknownComponent final : public scene::Component {
	public:
		explicit UnknownComponent(ComponentData data) : _data(std::move(data)) {}

		[[nodiscard]] const ComponentData& data() const noexcept { return _data; }

	private:
		ComponentData _data;
	};

	/// What a file must hold to find this scene again: every node but the root, parents before children and children in order.
	///
	/// A node without an id, or with the one of another node, receives a new one: this is the only change to the scene.
	/// What is pending destroy is left out. So is a component that is not in types, with a warning in category Asset.
	[[nodiscard]] SceneData captureScene(scene::Scene& scene, const scene::ComponentTypes& types);

	/// Creates the nodes of data in scene, below its root and after the nodes that are already there.
	///
	/// A component receives its values before its first onEnable(). One whose type is not in types becomes an UnknownComponent.
	/// A field that the component does not have is ignored, one that data does not have keeps its value. A value that the
	/// component refuses is a warning in category Asset, as is a second Transform on the same node, which is left out.
	///
	/// @pre The ids and the parents of data are right: decodeSceneFile and captureScene give nothing else.
	void buildScene(const SceneData& data, scene::Scene& scene, const scene::ComponentTypes& types);

	/// @name A part of a scene, for the commands of the editor (ADR-0029, section 6)
	/// @{

	/// Gives a new id to each node that has none, or the one of another node, as captureScene does.
	void giveIds(scene::Scene& scene);
	/// Gives new ids to the nodes of data, which keep their places: a copy, that can be built beside the first ones.
	void giveNewIds(SceneData& data);
	/// The same as captureScene for a node and all those below it. The node comes first, and keeps the id of its parent, which is not in the
	/// result.
	/// @pre They have ids: see giveIds.
	[[nodiscard]] SceneData captureNode(scene::Node& node, const scene::ComponentTypes& types);
	/// The same as buildScene, below parent. The nodes whose parent is not in data become its last children.
	void buildNodes(const SceneData& data, scene::Node& parent, const scene::ComponentTypes& types);
	/// The components of a node, in the order they were added, without what is pending destroy.
	[[nodiscard]] std::vector<ComponentData> captureComponents(scene::Node& node, const scene::ComponentTypes& types);
	/// Destroys the components of a node, then makes those of data in their place.
	/// @pre The scene is not in an update: Scene::flushDestroyed is called.
	void replaceComponents(scene::Node& node, const std::vector<ComponentData>& data, const scene::ComponentTypes& types);

	/// @}
}
