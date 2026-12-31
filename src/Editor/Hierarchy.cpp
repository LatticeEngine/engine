#include "Hierarchy.h"

#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Asset/SceneFile.h"
#include "EditorStyle.h"
#include "Math/MathsGeneral.h"
#include "Math/Quaternion.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "SceneEditor.h"
#include "UI/Menu.h"

namespace lattice::editor {
	namespace {
		// What the menu can add.
		struct NewNode {
			std::string name;
			std::vector<asset::ComponentData> components;
		};

		const std::vector<NewNode>& newNodes()
		{
			const auto shape = [](const char* name) {
				return std::vector<asset::ComponentData>{ { "Transform", {} }, { "MeshComponent", { { "mesh", std::string(name) } } } };
			};
			static const std::vector<NewNode> nodes{
				{ "node", {} },
				{ "cube", shape("Shapes:Cube") },
				{ "sphere", shape("Shapes:Sphere") },
				{ "plane", shape("Shapes:Plane") },
				{ "lamp", { { "Transform", {} }, { "Light", { { "type", std::string("Point") }, { "intensity", 800.0f } } } } },
				{ "sun", { { "Transform", { { "rotation", math::Quat::fromEuler(math::toRadians(45.0f), math::toRadians(-30.0f), 0.0f) } } }, { "Light", {} } } },
				{ "sky", { { "Sky", {} } } },
				{ "camera", { { "Transform", {} }, { "Camera", {} } } },
			};
			return nodes;
		}

		void addItems(scene::Node& parent, std::uint32_t depth, std::vector<ui::TreeItem>& items)
		{
			for (std::size_t i = 0; i < parent.childCount(); ++i)
			{
				scene::Node& node = parent.child(i);
				if (node.isPendingDestroy())
					continue;
				items.push_back({ node.id(), node.name().empty() ? "(no name)" : node.name(), depth, !node.isActiveInHierarchy() });
				addItems(node, depth + 1, items);
			}
		}
	}

	Hierarchy::Hierarchy(const ui::Font& font, SceneEditor& editor, ui::Menu& menu, std::function<math::Vec3()> newPlace)
		: _editor(editor), _menu(menu), _newPlace(std::move(newPlace))
	{
		ui::TreeEvents events;
		events.onSelected = [this](std::optional<std::uint64_t> id) { _editor.select(id.value_or(0)); };
		events.onMoved = [this](std::uint64_t id, std::uint64_t target, ui::TreePlace place) { move(id, target, place); };
		events.onMenu = [this](std::optional<std::uint64_t>, const math::Vec2& position) { openMenu(position); };
		_tree = &addChild<ui::Tree>(font, std::move(events), true, ui::TreeStyle{ .size = kTextSize });
	}

	void Hierarchy::update()
	{
		if (_version != _editor.version())
		{
			_version = _editor.version();
			std::vector<ui::TreeItem> items;
			addItems(_editor.scene().root(), 0, items);
			_tree->setItems(std::move(items));
		}
		if (_tree->selected().value_or(0) != _editor.selected())
			_tree->select(_editor.selected() != 0 ? std::optional(_editor.selected()) : std::nullopt);
	}

	void Hierarchy::move(std::uint64_t id, std::uint64_t target, ui::TreePlace place)
	{
		scene::Node* const moved = _editor.scene().findById(id);
		scene::Node* const node = _editor.scene().findById(target);
		if (moved == nullptr || node == nullptr)
			return;
		if (place == ui::TreePlace::Inside)
		{
			_editor.move(id, target, node->childCount() - (moved->parent() == node ? 1 : 0));
			return;
		}
		std::size_t index = node->siblingIndex() + (place == ui::TreePlace::After ? 1 : 0);
		if (moved->parent() == node->parent() && moved->siblingIndex() < index)
			--index;	// it leaves a hole before
		_editor.move(id, node->parent()->id(), index);
	}

	void Hierarchy::openMenu(const math::Vec2& position)
	{
		const std::uint64_t id = _editor.selected();
		std::vector<std::string> lines;
		for (const NewNode& node : newNodes())
			lines.push_back(std::format("New {}", node.name));
		const std::size_t count = lines.size();
		if (id != 0)
			lines.insert(lines.end(), { "New node inside", "Duplicate", "Delete" });
		_menu.open(position, std::move(lines), [this, id, count](std::size_t line) {
			if (line < count)
				_editor.createNode(newNodes()[line].name, 0, _newPlace ? _newPlace() : math::Vec3(), newNodes()[line].components);
			else if (line == count)
				_editor.createNode("node", id);
			else if (line == count + 1)
				_editor.duplicate(id);
			else
				_editor.remove(id);
		});
	}
}
