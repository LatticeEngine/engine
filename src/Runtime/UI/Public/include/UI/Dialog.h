#pragma once

/// @file
/// Dialog: a question in the middle of the window, that must be answered first (ADR-0029, section 7).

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

	/// How a Dialog looks. The colours are as for DrawList::addRect.
	struct DialogStyle {
		float size{ 15.0f };	///< of the letters, in pixels
		math::Vec4 behind{ 0.0f, 0.0f, 0.0f, 0.5f };	///< over the rest of the window
		math::Vec4 color{ math::srgbToLinear(math::Vec4(0.17f, 0.19f, 0.23f, 1.0f)) };
		math::Vec4 border{ math::srgbToLinear(math::Vec4(0.36f, 0.39f, 0.45f, 1.0f)) };
		math::Vec4 button{ math::srgbToLinear(math::Vec4(0.26f, 0.29f, 0.35f, 1.0f)) };
		math::Vec4 hovered{ math::srgbToLinear(math::Vec4(0.20f, 0.38f, 0.70f, 1.0f)) };
		math::Vec4 text{ math::srgbToLinear(math::Vec4(0.90f, 0.92f, 0.95f, 1.0f)) };
	};

	/// Asks a question, with a button for each answer. Until then, the mouse reaches nothing else. The keyboard does: the program looks at
	/// isOpen(), and calls answer() for Enter or Escape if it wants to.
	///
	/// One is enough for a whole interface: the last child of the root.
	class Dialog : public Widget {
	public:
		/// Closed. @param font must outlive it.
		explicit Dialog(const Font& font, const DialogStyle& style = {}) : _font(&font), _style(style) { setVisible(false); }

		/// Opens it, in place of the question that was there, which gets no answer.
		/// @param text UTF-8. Its lines end with \n.
		/// @param answers one for each button, at least one, from left to right.
		/// @param onAnswer called with the place of the answer, once the dialog is closed. It can ask another question.
		void ask(const std::string& text, std::vector<std::string> answers, std::function<void(std::size_t)> onAnswer);
		/// As a click on this button. Nothing happens if it is closed.
		void answer(std::size_t index);
		[[nodiscard]] bool isOpen() const noexcept { return isVisible(); }

		/// The lines of the question.
		[[nodiscard]] const std::vector<std::string>& lines() const noexcept { return _lines; }
		[[nodiscard]] const std::vector<std::string>& answers() const noexcept { return _answers; }
		/// Where a button is, in pixels of the window. Right once the widgets were arranged.
		[[nodiscard]] Rect buttonRect(std::size_t index) const noexcept { return _buttons.at(index); }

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
		[[nodiscard]] std::optional<std::size_t> buttonAt(const math::Vec2& position) const noexcept;

		const Font* _font;
		DialogStyle _style;
		std::vector<std::string> _lines;
		std::vector<std::string> _answers;
		std::function<void(std::size_t)> _onAnswer;
		Rect _box;
		std::vector<Rect> _buttons;
		std::optional<std::size_t> _pressed;	// the button that went down
		math::Vec2 _mouse{ -1.0f, -1.0f };
	};
}
