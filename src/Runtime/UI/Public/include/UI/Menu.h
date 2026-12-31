#pragma once

/// @file
/// Menu: a list over everything else, to choose one line (ADR-0029, section 7).

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "Math/Color.h"
#include "Math/Vector.h"
#include "UI/Widget.h"

namespace lattice::ui {
	class Font;

	/// How a Menu looks. The colours are as for DrawList::addRect.
	struct MenuStyle {
		float size{ 14.0f };	///< of the letters, in pixels
		math::Vec4 color{ math::srgbToLinear(math::Vec4(0.17f, 0.19f, 0.23f, 1.0f)) };
		math::Vec4 border{ math::srgbToLinear(math::Vec4(0.36f, 0.39f, 0.45f, 1.0f)) };
		math::Vec4 hovered{ math::srgbToLinear(math::Vec4(0.20f, 0.38f, 0.70f, 1.0f)) };
		math::Vec4 text{ math::srgbToLinear(math::Vec4(0.90f, 0.92f, 0.95f, 1.0f)) };
	};

	/// Shows lines where it is asked to, until one is clicked. A click outside, or the wheel once it is over, does not reach what is behind.
	///
	/// One is enough for a whole interface: the last child of the root, so that it is in front of the others.
	///
	/// ```cpp
	/// menu.open({ 200.0f, 100.0f }, { "Copy", "Paste" }, [](std::size_t line) { ... });
	/// ```
	class Menu : public Widget {
	public:
		/// Closed. @param font must outlive it.
		explicit Menu(const Font& font, const MenuStyle& style = {});

		/// Opens it, in place of the one that was open.
		/// @param position of its top left corner, in pixels of the window. It is moved if it would go out of the window.
		/// @param lines if there are too many, the wheel shows the others.
		/// @param onChosen called with the place of the line in lines, once the menu is closed. It can open another one.
		void open(const math::Vec2& position, std::vector<std::string> lines, std::function<void(std::size_t)> onChosen);
		/// Without choosing.
		void close() noexcept;
		[[nodiscard]] bool isOpen() const noexcept { return isVisible(); }

		[[nodiscard]] const std::vector<std::string>& lines() const noexcept { return _lines; }
		/// Where a line is, in pixels of the window. Right once the widgets were arranged.
		[[nodiscard]] Rect lineRect(std::size_t line) const noexcept;

	protected:
		math::Vec2 onMeasure() override { return { 0.0f, 0.0f }; }
		void onArrange() override;
		void onDraw(const Canvas& canvas) override;
		bool onMousePressed(platform::MouseButton button, const math::Vec2& position) override;
		void onMouseReleased(platform::MouseButton button, const math::Vec2& position) override;
		void onMouseMoved(const math::Vec2& position) override { _mouse = position; }
		void onMouseDragged(const math::Vec2& position) override { _mouse = position; }
		bool onMouseWheel(float notches) override;

	private:
		[[nodiscard]] std::optional<std::size_t> lineAt(const math::Vec2& position) const noexcept;

		const Font* _font;
		MenuStyle _style;
		float _lineHeight;	// in whole pixels
		std::vector<std::string> _lines;
		std::function<void(std::size_t)> _onChosen;
		math::Vec2 _asked{};	// the position given to open()
		Rect _box;				// what is drawn, in the window
		float _scroll{ 0.0f };	// how much is hidden above, in pixels
		math::Vec2 _mouse{ -1.0f, -1.0f };
	};
}
