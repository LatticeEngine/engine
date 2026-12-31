#pragma once

/// @file
/// Tree: lines that are inside others, as the nodes of a scene or the files of a folder (ADR-0029, section 7).

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

#include "Math/Color.h"
#include "Math/Vector.h"
#include "UI/Widget.h"

namespace lattice::ui {
	class Font;
	class ScrollBar;

	/// A line of a Tree.
	struct TreeItem {
		std::uint64_t id{ 0 };	///< says which one it is, from one list of items to the next: not twice in a list
		std::string text;		///< UTF-8, on one line
		std::uint32_t depth{ 0 };	///< how many items it is inside: one more than its parent, the last item before it that has less
		bool isDim{ false };	///< shown darker, as something that is off
	};

	/// Where an item is dropped, from the one under the mouse.
	enum class TreePlace : std::uint8_t {
		Before,	///< the same parent, just before it
		Inside,	///< its last child
		After	///< the same parent, just after it
	};

	/// What a Tree says, while the events are read. Each one can be empty.
	struct TreeEvents {
		/// The user chose another item, or none.
		std::function<void(std::optional<std::uint64_t> id)> onSelected;
		/// A double click, or Enter.
		std::function<void(std::uint64_t id)> onOpened;
		/// A click with the right button, on an item, which is then selected, or below the last one.
		std::function<void(std::optional<std::uint64_t> id, const math::Vec2& position)> onMenu;
		/// An item was dragged to another one, which is not below it. The tree does not change by itself: give it the new items. Without this
		/// function, nothing can be dropped in the tree.
		std::function<void(std::uint64_t id, std::uint64_t target, TreePlace place)> onMoved;
		/// An item was dragged out of the tree.
		/// @param position in pixels of the window.
		std::function<void(std::uint64_t id, const math::Vec2& position)> onDroppedOutside;
	};

	/// How a Tree looks. The colours are as for DrawList::addRect.
	struct TreeStyle {
		float size{ 14.0f };	///< of the letters, in pixels
		float indent{ 16.0f };	///< for each depth, in pixels
		math::Vec4 text{ math::srgbToLinear(math::Vec4(0.88f, 0.90f, 0.93f, 1.0f)) };
		math::Vec4 dim{ math::srgbToLinear(math::Vec4(1.0f, 1.0f, 1.0f, 0.35f)) };
		math::Vec4 selected{ math::srgbToLinear(math::Vec4(0.20f, 0.38f, 0.70f, 1.0f)) };
		math::Vec4 hovered{ math::srgbToLinear(math::Vec4(1.0f, 1.0f, 1.0f, 0.05f)) };
		math::Vec4 target{ math::srgbToLinear(math::Vec4(0.45f, 0.70f, 1.0f, 1.0f)) };	///< a line where the dragged item would go
	};

	/// Shows items, each one below its parent. A click on the arrow of an item hides what is inside it, or shows it again.
	///
	/// Once clicked, the arrows of the keyboard move the choice: Right opens an item, Left closes it or goes to its parent.
	///
	/// Only the lines that are seen are drawn.
	class Tree : public Widget {
	public:
		/// @param font must outlive it.
		/// @param isOpen whether the items that it has not seen yet show what is inside them.
		Tree(const Font& font, TreeEvents events, bool isOpen = true, const TreeStyle& style = {});

		/// Replaces the items. The ones that were there before, known by their id, stay open or closed, and selected.
		void setItems(std::vector<TreeItem> items);
		[[nodiscard]] const std::vector<TreeItem>& items() const noexcept { return _items; }

		[[nodiscard]] std::optional<std::uint64_t> selected() const noexcept { return _selected; }
		/// Selects an item, or none, without calling TreeEvents::onSelected. Opens what it is inside, and scrolls to show it.
		void select(std::optional<std::uint64_t> id);

		/// Shows or hides what is inside an item.
		void setOpen(std::uint64_t id, bool isOpen);
		[[nodiscard]] bool isOpen(std::uint64_t id) const { return _isOpenByDefault != _toggled.contains(id); }

		/// The items that are shown, from top to bottom: places in items().
		[[nodiscard]] const std::vector<std::size_t>& lines() const noexcept { return _lines; }
		/// Where a line is, in pixels of the window. It can be out of the widget.
		[[nodiscard]] Rect lineRect(std::size_t line) const noexcept;

	protected:
		math::Vec2 onMeasure() override;
		void onArrange() override;
		void onDraw(const Canvas& canvas) override;
		bool onMousePressed(platform::MouseButton button, const math::Vec2& position) override;
		void onMouseDragged(const math::Vec2& position) override;
		void onMouseReleased(platform::MouseButton button, const math::Vec2& position) override;
		void onMouseMoved(const math::Vec2& position) override { _mouse = position; }
		bool onMouseWheel(float notches) override;
		[[nodiscard]] bool wantsKeyboard() const noexcept override { return true; }
		bool onKeyPressed(platform::Key key, const Modifiers& modifiers) override;

	private:
		struct Drop {
			std::size_t line;
			TreePlace place;
		};

		// Whether the next item is inside this one.
		[[nodiscard]] bool hasChildren(std::size_t item) const noexcept;
		// Finds _lines again.
		void updateLines();
		[[nodiscard]] std::optional<std::size_t> lineAt(const math::Vec2& position) const noexcept;
		[[nodiscard]] std::optional<std::size_t> lineOf(std::uint64_t id) const noexcept;
		// The item that this one is inside.
		[[nodiscard]] std::optional<std::size_t> parentOf(std::size_t item) const noexcept;
		// The user selects it.
		void choose(std::optional<std::uint64_t> id);
		void show(std::size_t line) noexcept;
		// Where the dragged item would go. Nothing if it cannot.
		[[nodiscard]] std::optional<Drop> dropAt(const math::Vec2& position) const noexcept;

		const Font* _font;
		TreeEvents _events;
		TreeStyle _style;
		ScrollBar* _bar;	// a child
		float _lineHeight;	// in whole pixels
		bool _isOpenByDefault;
		std::vector<TreeItem> _items;
		std::vector<std::size_t> _lines;
		std::unordered_set<std::uint64_t> _toggled;	// those that are not as _isOpenByDefault says
		std::optional<std::uint64_t> _selected;

		math::Vec2 _mouse{ -1.0f, -1.0f };
		math::Vec2 _start{};						// where the button went down
		std::optional<std::uint64_t> _dragged;		// the item under it then
		bool _isDragging{ false };					// the mouse went far enough
		double _lastClick{ -1.0 };					// in seconds, for the double click
		std::optional<std::uint64_t> _lastClicked;
	};
}
