#pragma once

/// @file
/// Hierarchy: the panel with the tree of the nodes (ADR-0029, section 8).

#include <cstdint>
#include <functional>

#include "Math/Vector.h"
#include "UI/Tree.h"
#include "UI/Widget.h"

namespace lattice::ui {
	class Font;
	class Menu;
}

namespace lattice::editor {
	class SceneEditor;

	/// Shows the nodes of the scene. A click selects one, dragging it puts it below another or changes its place, and the right button opens
	/// what can be done with it.
	class Hierarchy final : public ui::Widget {
	public:
		/// @param menu opened by a click with the right button. All of them must outlive it.
		/// @param newPlace where a new node goes, in the world. Empty: at the origin.
		Hierarchy(const ui::Font& font, SceneEditor& editor, ui::Menu& menu, std::function<math::Vec3()> newPlace = {});

		/// Shows the scene as it is now. Once per frame, between the events and the drawing.
		void update();
		[[nodiscard]] ui::Tree& tree() noexcept { return *_tree; }

	private:
		void move(std::uint64_t id, std::uint64_t target, ui::TreePlace place);
		void openMenu(const math::Vec2& position);

		SceneEditor& _editor;
		ui::Menu& _menu;
		std::function<math::Vec3()> _newPlace;
		ui::Tree* _tree;	// a child
		std::uint64_t _version{ 0 };	// SceneEditor::version() of what is shown
	};
}
