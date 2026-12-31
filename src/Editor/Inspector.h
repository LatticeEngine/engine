#pragma once

/// @file
/// Inspector: the panel with the components of the selected node (ADR-0029, section 8).

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "Scene/Fields.h"
#include "UI/Widget.h"

namespace lattice::ui {
	class Column;
	class Font;
	class Menu;
	class ScrollArea;
	class TextField;
}

namespace lattice::editor {
	class SceneEditor;

	/// The names that a field can designate: the ones of the meshes, or of the materials.
	using AssetNames = std::function<std::vector<std::string>(scene::FieldAsset)>;

	/// Shows the node that is selected, its components and their fields, as Component::describe gives them: it knows no component.
	/// Each change goes through the SceneEditor.
	class Inspector final : public ui::Widget {
	public:
		/// @param menu opened to choose a value or a component. All of them must outlive it.
		Inspector(const ui::Font& font, SceneEditor& editor, ui::Menu& menu, AssetNames assetNames);

		/// Shows the node as it is now. Once per frame, between the events and the drawing.
		void update();

		/// The widgets that show a field, for the tests: a row, with its name then its value. Null if there is none.
		/// @param component its place on the node.
		[[nodiscard]] ui::Widget* row(std::size_t component, std::string_view field) noexcept;

		/// "fieldOfView" gives "Field of view".
		[[nodiscard]] static std::string label(std::string_view name);

	private:
		// The widgets of a field.
		struct Row {
			std::size_t component;
			std::string field;
			ui::Widget* widget;
			std::function<void(const scene::Field&)> show;	// gives them the value of the field
		};

		void rebuild();
		void addHeader(ui::Column& column);
		void addComponent(ui::Column& column, std::size_t index);
		void addField(ui::Column& column, std::size_t component, const scene::Field& field);
		void openComponentMenu();

		// Adds the fields of the numbers of a vector. get and set convert between what is kept and what is shown.
		std::function<void(const scene::Field&)> addNumbers(ui::Widget& row, std::size_t component, const scene::Field& field);
		std::function<void(const scene::Field&)> addRotation(ui::Widget& row, std::size_t component, const scene::Field& field);
		std::function<void(const scene::Field&)> addText(ui::Widget& row, std::size_t component, const scene::Field& field);
		void set(std::size_t component, const std::string& field, const scene::FieldValue& value, bool isDone = true);

		const ui::Font& _font;
		SceneEditor& _editor;
		ui::Menu& _menu;
		AssetNames _assetNames;
		ui::ScrollArea* _area;	// a child
		std::uint64_t _version{ 0 };	// SceneEditor::version() of what is shown
		std::uint64_t _shown{ 0 };		// the node
		std::vector<Row> _rows;
	};
}
