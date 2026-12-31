#pragma once

/// @file
/// Text: a widget that shows one line of text (ADR-0029, section 7).

#include <string>
#include <utility>

#include "Math/Vector.h"
#include "UI/Widget.h"

namespace lattice::ui {
	class Font;

	/// How a Text looks.
	struct TextStyle {
		float size{ 16.0f };						///< of the letters, in pixels: see Font
		math::Vec4 color{ 1.0f, 1.0f, 1.0f, 1.0f };	///< as for DrawList::addRect
	};

	/// One line of text. It would like exactly the room of its letters.
	///
	/// In a larger place, it is on the left and in the middle of the height. In a smaller one, it goes out of it.
	class Text : public Widget {
	public:
		/// @param font must outlive it.
		/// @param text UTF-8, on one line.
		Text(const Font& font, std::string text, const TextStyle& style = {}) : _font(&font), _text(std::move(text)), _style(style) {}

		/// Its size changes at the next Widget::measure.
		void setText(std::string text) { _text = std::move(text); }
		[[nodiscard]] const std::string& text() const noexcept { return _text; }

	protected:
		math::Vec2 onMeasure() override;
		void onDraw(const Canvas& canvas) override;

	private:
		const Font* _font;
		std::string _text;
		TextStyle _style;
	};
}
