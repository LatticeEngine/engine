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

		std::uint64_t randomId()
		{
			static std::mt19937_64 random{ std::random_device{}() };	// a die with 2^64 faces
			std::uint64_t id = kNoNodeId;
			while (id == kNoNodeId)
				id = random();
			return id;
		}

		void giveId(scene::Node& node, Ids& ids)
		{
			while (node.id() == kNoNodeId || ids.find(node.id()) != ids.end())	// it has none, or it is taken
				node.setId(randomId());
			ids.insert(node.id());
		}

		void giveIdsBelow(scene::Node& parent, Ids& ids)
		{
			for (std::size_t i = 0; i < parent.childCount(); ++i)
			{
				if (parent.child(i).isPendingDestroy())
					continue;
				giveId(parent.child(i), ids);
				giveIdsBelow(parent.child(i), ids);
			}
		}

		// One node, without the ones below it. It has an id.
		NodeData captureOne(scene::Node& node, const scene::ComponentTypes& types)
		{
			NodeData data;
			data.id = node.id();
			data.parent = node.parent() != nullptr ? node.parent()->id() : kNoNodeId;
			data.name = node.name();
			data.active = node.activeSelf();
			for (scene::Component* component : node.getComponents<scene::Component>())
				if (!component->isPendingDestroy())
					captureComponent(*component, types, data);
			return data;
		}

		void captureChildren(scene::Node& parent, const scene::ComponentTypes& types, Ids& ids, SceneData& data)
		{
			for (std::size_t i = 0; i < parent.childCount(); ++i)
			{
				scene::Node& child = parent.child(i);
				if (child.isPendingDestroy())
					continue;

				giveId(child, ids);
				data.nodes.push_back(captureOne(child, types));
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
		buildNodes(data, scene.root(), types);
	}

	void buildNodes(const SceneData& data, scene::Node& below, const scene::ComponentTypes& types)
	{
		std::unordered_map<std::uint64_t, scene::Node*> nodes;
		for (const NodeData& nodeData : data.nodes)
		{
			const auto found = nodes.find(nodeData.parent);
			scene::Node& parent = found != nodes.end() ? *found->second : below;
			scene::Node& node = below.scene().createNode(nodeData.name, parent);
			node.setId(nodeData.id);
			nodes[nodeData.id] = &node;

			node.setActive(false);
			Filled filled;
			for (const ComponentData& component : nodeData.components)
				buildComponent(component, node, types, filled);

			node.setActive(nodeData.active);
		}
	}

	void giveIds(scene::Scene& scene)
	{
		Ids ids;
		giveIdsBelow(scene.root(), ids);
	}

	void giveNewIds(SceneData& data)
	{
		std::unordered_map<std::uint64_t, std::uint64_t> changed;
		for (NodeData& node : data.nodes)
		{
			node.id = changed[node.id] = randomId();
			if (const auto parent = changed.find(node.parent); parent != changed.end())
				node.parent = parent->second;
		}
	}

	SceneData captureNode(scene::Node& node, const scene::ComponentTypes& types)
	{
		SceneData data;
		Ids ids;
		giveId(node, ids);
		data.nodes.push_back(captureOne(node, types));
		captureChildren(node, types, ids, data);
		return data;
	}

	std::vector<ComponentData> captureComponents(scene::Node& node, const scene::ComponentTypes& types)
	{
		return captureOne(node, types).components;
	}

	void replaceComponents(scene::Node& node, const std::vector<ComponentData>& data, const scene::ComponentTypes& types)
	{
		const bool wasActive = node.activeSelf();
		const std::vector<scene::Component*> old = node.getComponents<scene::Component>();
		for (auto component = old.rbegin(); component != old.rend(); ++component)	// what requires another one goes first
			node.removeComponent(**component);
		node.scene().flushDestroyed();

		node.setActive(false);	// they are enabled once they have their values
		Filled filled;
		for (const ComponentData& component : data)
			buildComponent(component, node, types, filled);
		node.setActive(wasActive);
	}
}
