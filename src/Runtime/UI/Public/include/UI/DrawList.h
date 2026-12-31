#pragma once

/// @file
/// DrawList: what an interface draws in one frame, as triangles (ADR-0029, section 7).

#include <cstdint>
#include <string_view>
#include <vector>

#include "Math/Vector.h"
#include "UI/Rect.h"

namespace lattice::ui {
	class Font;
	class GlyphAtlas;

	/// A corner of a triangle, as the GPU reads it.
	struct Vertex {
		math::Vec2 position;	///< in pixels, from the top left corner of the window
		math::Vec4 color;		///< linear, already multiplied by its alpha: see rhi::BlendMode::Premultiplied
		/// Which point of the image of the GlyphAtlas it shows, in pixels of that image. The middle of its first pixel, which is always
		/// full, gives the colour alone.
		math::Vec2 imagePosition{ 0.5f, 0.5f };
	};

	/// Triangles that follow each other in the list and are cut by the same rectangle: one draw of the GPU.
	struct DrawCommand {
		Rect clip;						///< nothing is drawn outside
		std::uint32_t firstIndex{ 0 };	///< in DrawList::indices
		std::uint32_t indexCount{ 0 };
	};

	/// The triangles of an interface, made again each frame. The last one added is on top.
	///
	/// ```cpp
	/// list.begin({ 1280.0f, 720.0f });
	/// list.addRect({ 10.0f, 10.0f, 200.0f, 400.0f }, grey);		// a panel
	/// list.pushClip({ 10.0f, 10.0f, 200.0f, 400.0f });
	/// list.addRect({ 20.0f, 20.0f, 500.0f, 30.0f }, blue);		// too wide: cut at the side of the panel
	/// list.popClip();
	/// ```
	///
	/// It draws nothing by itself and knows nothing of the GPU.
	class DrawList {
	public:
		/// Starts a frame: forgets the triangles of the previous one, and cuts at the sides of the window.
		/// @param size of the window, in pixels.
		void begin(const math::Vec2& size);

		/// Adds a rectangle of one colour, as two triangles, clockwise.
		///
		/// Nothing is added if it cannot be seen: empty, without alpha, or all of it outside the current clip.
		/// @param color linear, not multiplied by its alpha: (1, 0, 0, 0.5) is a red glass.
		void addRect(const Rect& rect, const math::Vec4& color);

		/// Adds a line of text, one rectangle for each letter that can be seen.
		///
		/// The letters are put on whole pixels, or they would be blurred.
		/// @param atlas keeps the image of the letters; the same one for all the texts of a list.
		/// @param text UTF-8, on one line.
		/// @param position the top left corner of the line, in pixels: see Font::ascent.
		/// @param size of the letters, in pixels: see Font.
		/// @param color as for addRect.
		/// @return The width of the text, in pixels: the next one can start there.
		float addText(GlyphAtlas& atlas, const Font& font, std::string_view text, const math::Vec2& position, float size, const math::Vec4& color);

		/// What is added from now on is cut by rect, and still by the clips before it: a child never goes out of its parent.
		void pushClip(const Rect& rect);
		/// Back to the clip before the last pushClip.
		/// @pre One pushClip for each popClip, since begin.
		void popClip();

		[[nodiscard]] const std::vector<Vertex>& vertices() const noexcept { return _vertices; }
		/// Three for each triangle: places in vertices().
		[[nodiscard]] const std::vector<std::uint32_t>& indices() const noexcept { return _indices; }
		/// In the order to draw them. A new one only starts when the clip changes, and none is empty.
		[[nodiscard]] const std::vector<DrawCommand>& commands() const noexcept { return _commands; }

	private:
		// Two triangles, which show the part image of the atlas. A part without a size is one point, the same for all the rectangle.
		void addQuad(const Rect& rect, const Rect& image, const math::Vec4& color);

		std::vector<Vertex> _vertices;
		std::vector<std::uint32_t> _indices;
		std::vector<DrawCommand> _commands;
		std::vector<Rect> _clips;	// the window first, the current one last
	};
}
