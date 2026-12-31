#include "UI/Text.h"

#include "UI/Canvas.h"
#include "UI/DrawList.h"
#include "UI/Font.h"

namespace lattice::ui {
	math::Vec2 Text::onMeasure()
	{
		return { _font->width(_text, _style.size), _font->lineHeight(_style.size) };
	}

	void Text::onDraw(const Canvas& canvas)
	{
		const float top = rect().y + (rect().height - _font->lineHeight(_style.size)) / 2.0f;	// in the middle of the height
		canvas.list.addText(canvas.glyphs, *_font, _text, { rect().x, top }, _style.size, _style.color);
	}
}
