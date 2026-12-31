#include "SceneEditor.h"

#include <algorithm>
#include <format>
#include <memory>
#include <utility>

#include "Asset/SceneConversion.h"
#include "Logging/Logger.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"

namespace lattice::editor {
	using scene::Node;

	namespace {
		// The values of a Transform, as in a file. Empty without one.
		std::vector<asset::FieldData> transformOf(Node& node)
		{
			std::vector<asset::FieldData> values;
			if (node.transform() == nullptr)
				return values;
			scene::Fields fields;
			node.transform()->describe(fields);
			for (const scene::Field& field : fields.all())
				values.push_back({ field.name(), field.value() });
			return values;
		}

		void giveTransform(Node& node, const std::vector<asset::FieldData>& values)
		{
			if (node.transform() == nullptr)
				return;
			scene::Fields fields;
			node.transform()->describe(fields);
			for (const asset::FieldData& value : values)
				if (const scene::Field* field = fields.find(value.name))
					field->write(value.value);
		}
	}

	Node* SceneEditor::find(std::uint64_t id) noexcept
	{
		return id == 0 ? &_scene.root() : _scene.findById(id);
	}

	Node* SceneEditor::selectedNode() noexcept
	{
		return _scene.findById(_selected);
	}

	std::string SceneEditor::nameOf(Node* node)
	{
		return node != nullptr ? node->name() : std::string();
	}

	// ---- The commands ------------------------------------------------------------------------

	void SceneEditor::run(std::string name, std::function<void()> undo, std::function<void()> redo)
	{
		redo();
		keep({ std::move(name), {}, false, std::move(undo), std::move(redo) });
	}

	void SceneEditor::keep(Command command)
	{
		if (_done < _commands.size())
		{
			_commands.erase(_commands.begin() + static_cast<std::ptrdiff_t>(_done), _commands.end());
			if (_saved != kNever && _saved > _done)
				_saved = kNever;	// that scene was among what is forgotten
		}
		_commands.push_back(std::move(command));
		++_done;
	}

	void SceneEditor::undo()
	{
		if (!canUndo())
			return;
		Command& command = _commands[--_done];
		command.isOpen = false;
		command.undo();
		++_version;
	}

	void SceneEditor::redo()
	{
		if (!canRedo())
			return;
		_commands[_done++].redo();
		++_version;
	}

	std::string_view SceneEditor::undoName() const noexcept
	{
		return canUndo() ? std::string_view(_commands[_done - 1].name) : std::string_view();
	}

	std::string_view SceneEditor::redoName() const noexcept
	{
		return canRedo() ? std::string_view(_commands[_done].name) : std::string_view();
	}

	bool SceneEditor::isModified() const noexcept
	{
		if (_saved == kNever)
			return true;
		for (std::size_t i = std::min(_done, _saved); i < std::max(_done, _saved); ++i)
			if (_commands[i].isScene)
				return true;
		return false;
	}

	void SceneEditor::addChange(std::string name, std::function<void()> undo, std::function<void()> redo)
	{
		keep({ std::move(name), {}, false, std::move(undo), std::move(redo), false });
	}

	void SceneEditor::markSaved() noexcept
	{
		_saved = _done;
		if (_done > 0)
			_commands[_done - 1].isOpen = false;	// what comes next is another change, or it would look saved
	}

	void SceneEditor::reset() noexcept
	{
		_commands.clear();
		_done = 0;
		_saved = 0;
		_selected = 0;
		_memory.reset();
		++_version;
	}

	void SceneEditor::sceneReplaced()
	{
		if (selectedNode() == nullptr)
			_selected = 0;
		++_version;
	}

	void SceneEditor::beginTrial()
	{
		if (_done > 0)
			_commands[_done - 1].isOpen = false;
		_memory = Memory{ _selected, _commands, _done, _saved };
	}

	void SceneEditor::endTrial()
	{
		if (!_memory)
			return;
		_selected = _memory->selected;
		_commands = std::move(_memory->commands);
		_done = _memory->done;
		_saved = _memory->saved;
		_memory.reset();
		sceneReplaced();
	}

	// ---- What the commands do ----------------------------------------------------------------

	void SceneEditor::build(const asset::SceneData& nodes, std::uint64_t parent, std::size_t index)
	{
		Node* const below = find(parent);
		if (below == nullptr || nodes.nodes.empty())
			return;
		asset::buildNodes(nodes, *below, _types);
		if (Node* const node = _scene.findById(nodes.nodes.front().id))
			node->setSiblingIndex(index);
		++_version;
	}

	void SceneEditor::destroy(std::uint64_t id)
	{
		if (Node* const node = _scene.findById(id))
		{
			_scene.destroy(*node);
			_scene.flushDestroyed();	// its id can come back at once
			++_version;
		}
		if (selectedNode() == nullptr)
			_selected = 0;
	}

	void SceneEditor::place(std::uint64_t id, std::uint64_t parent, std::size_t index, const std::vector<asset::FieldData>& transform)
	{
		Node* const node = _scene.findById(id);
		Node* const below = find(parent);
		if (node == nullptr || below == nullptr)
			return;
		node->setParent(*below, false);
		node->setSiblingIndex(index);
		giveTransform(*node, transform);
		++_version;
	}

	void SceneEditor::replace(std::uint64_t id, const std::vector<asset::ComponentData>& components)
	{
		if (Node* const node = _scene.findById(id))
			asset::replaceComponents(*node, components, _types);
		++_version;
	}

	bool SceneEditor::write(std::uint64_t id, std::size_t component, const std::string& field, const scene::FieldValue& value)
	{
		Node* const node = _scene.findById(id);
		if (node == nullptr)
			return false;
		const std::vector<scene::Component*> components = componentsOf(*node);
		if (component >= components.size())
			return false;
		scene::Fields fields;
		components[component]->describe(fields);
		const scene::Field* const found = fields.find(field);
		return found != nullptr && found->write(value);
	}

	// ---- Nodes -------------------------------------------------------------------------------

	std::uint64_t SceneEditor::createNode(std::string name, std::uint64_t parent, const math::Vec3& position, std::vector<asset::ComponentData> components)
	{
		if (components.empty())
			components.push_back({ "Transform", {} });
		for (asset::ComponentData& component : components)
			if (component.type == "Transform")
			{
				std::erase_if(component.fields, [](const asset::FieldData& field) { return field.name == "position"; });
				component.fields.push_back({ "position", position });
				break;
			}
		asset::SceneData data;
		data.nodes.push_back({ 1, 0, std::move(name), true, std::move(components) });
		addNodes(std::move(data), parent, "Create");
		return _selected;
	}

	void SceneEditor::addNodes(asset::SceneData nodes, std::uint64_t parent, std::string what)
	{
		Node* const below = find(parent);
		if (below == nullptr || nodes.nodes.empty())
			return;
		asset::giveNewIds(nodes);
		const std::uint64_t id = nodes.nodes.front().id;
		std::string name = std::format("{} {}", what, nodes.nodes.front().name);
		const std::size_t index = below->childCount();
		const auto shared = std::make_shared<const asset::SceneData>(std::move(nodes));	// one copy for the two functions
		run(std::move(name), [this, id] { destroy(id); }, [this, shared, parent, index, id] {
			build(*shared, parent, index);
			select(id);
		});
	}

	void SceneEditor::remove(std::uint64_t id)
	{
		Node* const node = _scene.findById(id);
		if (node == nullptr || node->isRoot())
			return;
		const auto nodes = std::make_shared<const asset::SceneData>(asset::captureNode(*node, _types));
		const std::uint64_t parent = node->parent()->id();
		const std::size_t index = node->siblingIndex();
		run(std::format("Delete {}", node->name()), [this, nodes, parent, index, id] {
			build(*nodes, parent, index);
			select(id);
		}, [this, id] { destroy(id); });
	}

	void SceneEditor::duplicate(std::uint64_t id)
	{
		Node* const node = _scene.findById(id);
		if (node == nullptr || node->isRoot())
			return;
		asset::SceneData nodes = asset::captureNode(*node, _types);
		asset::giveNewIds(nodes);
		const std::uint64_t copy = nodes.nodes.front().id;
		const std::uint64_t parent = node->parent()->id();
		const std::size_t index = node->siblingIndex() + 1;
		const auto shared = std::make_shared<const asset::SceneData>(std::move(nodes));
		run(std::format("Duplicate {}", node->name()), [this, copy] { destroy(copy); }, [this, shared, parent, index, copy] {
			build(*shared, parent, index);
			select(copy);
		});
	}

	void SceneEditor::rename(std::uint64_t id, std::string name)
	{
		Node* const node = _scene.findById(id);
		if (node == nullptr || node->name() == name)
			return;
		const auto give = [this, id](const std::string& given) {
			if (Node* const found = _scene.findById(id))
				found->setName(given);
			++_version;
		};
		run(std::format("Rename {}", node->name()), [give, before = node->name()] { give(before); }, [give, after = std::move(name)] { give(after); });
	}

	void SceneEditor::setActive(std::uint64_t id, bool isActive)
	{
		Node* const node = _scene.findById(id);
		if (node == nullptr || node->activeSelf() == isActive)
			return;
		const auto give = [this, id](bool active) {
			if (Node* const found = _scene.findById(id))
				found->setActive(active);
			++_version;
		};
		run(std::format("{} {}", isActive ? "Show" : "Hide", node->name()), [give, isActive] { give(!isActive); }, [give, isActive] { give(isActive); });
	}

	void SceneEditor::move(std::uint64_t id, std::uint64_t parent, std::size_t index)
	{
		Node* const node = _scene.findById(id);
		Node* const below = find(parent);
		if (node == nullptr || node->isRoot() || below == nullptr || below == node || below->isDescendantOf(*node))
			return;
		const std::uint64_t oldParent = node->parent()->id();
		const std::size_t oldIndex = node->siblingIndex();
		if (oldParent == parent && oldIndex == index)
			return;
		const std::vector<asset::FieldData> before = transformOf(*node);
		// Moved once, to know its new local values: the ones that keep it where it is.
		node->setParent(*below);
		const std::vector<asset::FieldData> after = transformOf(*node);
		run(std::format("Move {}", node->name()), [this, id, oldParent, oldIndex, before] { place(id, oldParent, oldIndex, before); },
			[this, id, parent, index, after] { place(id, parent, index, after); });
	}

	// ---- Components --------------------------------------------------------------------------

	std::vector<scene::Component*> SceneEditor::componentsOf(Node& node)
	{
		std::vector<scene::Component*> components = node.getComponents<scene::Component>();
		std::erase_if(components, [](const scene::Component* component) { return component->isPendingDestroy(); });
		return components;
	}

	void SceneEditor::addComponent(std::uint64_t id, std::string_view type)
	{
		Node* const node = _scene.findById(id);
		const scene::ComponentType* const found = _types.find(type);
		if (node == nullptr || found == nullptr)
			return;
		if (type == "Transform" && node->transform() != nullptr)
		{
			LATTICE_LOG_WARN(Core, "{} already has a Transform", node->name());
			return;
		}
		const std::vector<asset::ComponentData> before = asset::captureComponents(*node, _types);
		// Added once, to know what comes with it.
		found->addTo(*node);
		const std::vector<asset::ComponentData> after = asset::captureComponents(*node, _types);
		++_version;
		keep({ std::format("Add {} to {}", type, node->name()), {}, false, [this, id, before] { replace(id, before); }, [this, id, after] { replace(id, after); } });
	}

	void SceneEditor::removeComponent(std::uint64_t id, std::size_t component)
	{
		Node* const node = _scene.findById(id);
		if (node == nullptr)
			return;
		const std::vector<asset::ComponentData> before = asset::captureComponents(*node, _types);
		if (component >= before.size())
			return;
		std::vector<asset::ComponentData> after = before;
		after.erase(after.begin() + static_cast<std::ptrdiff_t>(component));
		const std::string type = before[component].type;
		replace(id, after);
		// It came back with a component that requires it.
		if (asset::captureComponents(*node, _types).size() == before.size())
		{
			LATTICE_LOG_WARN(Core, "{} cannot be removed from {}: another component needs it", type, node->name());
			replace(id, before);
			return;
		}
		keep({ std::format("Remove {} from {}", type, node->name()), {}, false, [this, id, before] { replace(id, before); }, [this, id, after] { replace(id, after); } });
	}

	bool SceneEditor::setField(std::uint64_t id, std::size_t component, std::string_view field, const scene::FieldValue& value, bool isDone)
	{
		Node* const node = _scene.findById(id);
		if (node == nullptr)
			return false;
		const std::vector<scene::Component*> components = componentsOf(*node);
		if (component >= components.size())
			return false;

		// A setter can change other fields too, as the far plane of a camera: all of them are kept.
		const auto valuesOf = [](scene::Component& described) {
			scene::Fields fields;
			described.describe(fields);
			std::vector<asset::FieldData> values;
			for (const scene::Field& each : fields.all())
				values.push_back({ each.name(), each.value() });
			return values;
		};
		const std::vector<asset::FieldData> before = valuesOf(*components[component]);
		if (!write(id, component, std::string(field), value))
			return false;
		const std::vector<asset::FieldData> after = valuesOf(*components[component]);

		const auto give = [this, id, component](const std::vector<asset::FieldData>& values) {
			for (const asset::FieldData& each : values)
				write(id, component, each.name, each.value);
		};
		const std::string key = std::format("{} {} {}", id, component, field);
		Command* const last = _done > 0 && _done == _commands.size() ? &_commands.back() : nullptr;
		if (last != nullptr && last->isOpen && last->key == key)
		{
			last->redo = [give, after] { give(after); };
			last->isOpen = !isDone;
			return true;
		}
		if (after == before)
			return true;	// the same value: nothing to undo
		keep({ std::format("Change {} of {}", field, nameOf(node)), key, !isDone, [give, before] { give(before); }, [give, after] { give(after); } });
		return true;
	}
}
