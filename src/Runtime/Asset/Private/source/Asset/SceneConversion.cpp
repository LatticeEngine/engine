#include "Asset/SceneConversion.h"

#include <unordered_set>
#include <random>
#include <unordered_map>

#include "Logging/Logger.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Fields.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"

namespace lattice::asset {
	namespace {
		using Ids = std::unordered_set<std::uint64_t>;
		// The components of a node that already have their values.
		using Filled = std::unordered_set<const scene::Component*>;

		void captureComponent(scene::Component& component, const scene::ComponentTypes& types, NodeData& node)
		{
			const auto* unknown = dynamic_cast<const UnknownComponent*>(&component);
			if (unknown != nullptr)
			{
				node.components.push_back(unknown->data());
				return;
			}

			const scene::ComponentType* type = types.find(component);

			if (type == nullptr)
			{
				LATTICE_LOG_WARN(Asset, "Node {}: a component whose type has no name is not saved", node.name);
				return;
			}

			ComponentData data;
			data.type = type->name;
			scene::Fields fields;
			component.describe(fields);
			
			for (const scene::Field& field : fields.all())
			{
				data.fields.push_back({ field.name(), field.value() });
			}

			node.components.push_back(data);
		}

		void giveId(scene::Node& node, Ids& ids)
		{
			static std::mt19937_64 random{ std::random_device{}() };	// a die with 2^64 faces
			while (node.id() == kNoNodeId || ids.find(node.id()) != ids.end())	// it has none, or it is taken
				node.setId(random());
			ids.insert(node.id());
		}

		void captureChildren(scene::Node& parent, const scene::ComponentTypes& types, Ids& ids, SceneData& data)
		{
			for (std::size_t i = 0; i < parent.childCount(); ++i)
			{
				scene::Node& child = parent.child(i);
				if (child.isPendingDestroy())
					continue;

				giveId(child, ids);
				NodeData node;
				node.id = child.id();
				node.parent = parent.id();
				node.name = child.name();
				node.active = child.activeSelf();

				for (const auto& component : child.getComponents<scene::Component>())
				{
					if (component->isPendingDestroy())
						continue;

					captureComponent(*component, types, node);
				}

				data.nodes.push_back(node);
				captureChildren(child, types, ids, data);
			}	
		}

		// One that came with another component and waits for its values, or nullptr.
		scene::Component* findWaiting(scene::Node& node, const scene::ComponentType* type, const scene::ComponentTypes& types, const Filled& filled)
		{
			for (scene::Component* component : node.getComponents<scene::Component>())
				if (types.find(*component) == type && filled.find(component) == filled.end())
					return component;
			return nullptr;
		}

		void buildComponent(const ComponentData& data, scene::Node& node, const scene::ComponentTypes& types, Filled& filled)
		{
			const scene::ComponentType* type = types.find(data.type);
			if (!type)
			{
				node.addComponent<UnknownComponent>(data);
				return;
			}

			scene::Component* component = findWaiting(node, type, types, filled);
			if (component == nullptr)
			{
				if (data.type == "Transform" && node.transform() != nullptr)
				{
					LATTICE_LOG_WARN(Asset, "Node {}: a second Transform is left out", node.name());
					return;
				}
				component = &type->addTo(node);
			}
			filled.insert(component);

			scene::Fields fields;
			component->describe(fields);

			for (const FieldData& fieldData : data.fields)
			{
				const scene::Field* field = fields.find(fieldData.name);
				if (field == nullptr)
					continue;		// the component does not have it any more
				if (!field->write(fieldData.value))
					LATTICE_LOG_WARN(Asset, "Node {}: {} refuses the value of {}", node.name(), data.type, fieldData.name);
			}
		}
	}
	SceneData captureScene(scene::Scene& scene, const scene::ComponentTypes& types)
	{
		SceneData data;
		Ids ids;
		captureChildren(scene.root(), types, ids, data);	// the node at the top of the tree
		return data;
	}

	void buildScene(const SceneData& data, scene::Scene& scene, const scene::ComponentTypes& types)
	{
		std::unordered_map<std::uint64_t, scene::Node*> nodes{ { kNoNodeId, &scene.root() } };
		for (const NodeData& nodeData : data.nodes)
		{
			scene::Node& parent = *nodes.at(nodeData.parent);
			scene::Node& node = scene.createNode(nodeData.name, parent);
			node.setId(nodeData.id);
			nodes[nodeData.id] = &node;

			node.setActive(false);
			Filled filled;
			for (const ComponentData& component : nodeData.components)
				buildComponent(component, node, types, filled);

			node.setActive(nodeData.active);
		}
	}
}
