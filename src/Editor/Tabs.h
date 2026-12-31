#pragma once

/// @file
/// Tabs: several panels in one place (ADR-0029, section 8).

#include <cstddef>
#include <string>
#include <vector>

#include "UI/Stack.h"

namespace lattice::ui {
	class Button;
	class Font;
}

namespace lattice::editor {
	/// A row of names, then the panel of the one that was clicked.
	class Tabs final : public ui::Column {
	public:
		/// @param font must outlive it.
		explicit Tabs(const ui::Font& font);

		/// Adds a panel, after the others. The first one is shown.
		/// @return Where to put what it holds.
		ui::Widget& add(std::string title);
		void show(std::size_t tab);
		[[nodiscard]] std::size_t shown() const noexcept { return _shown; }

	private:
		const ui::Font& _font;
		// These belong to the widget.
		ui::Row* _titles;
		ui::Widget* _place;
		std::vector<ui::Button*> _buttons;
		std::size_t _shown{ 0 };
	};

	/// Whether a widget and all those that it is inside are visible.
	[[nodiscard]] bool isShown(const ui::Widget& widget) noexcept;
}
