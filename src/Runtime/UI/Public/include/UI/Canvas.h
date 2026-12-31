#pragma once

/// @file
/// Canvas: where widgets draw (ADR-0029, section 7).

namespace lattice::ui {
	class DrawList;
	class GlyphAtlas;

	/// What a widget needs to draw. It only lives during Widget::draw: do not keep it.
	struct Canvas {
		DrawList& list;		///< takes the rectangles and the letters
		GlyphAtlas& glyphs;	///< for DrawList::addText
	};
}
