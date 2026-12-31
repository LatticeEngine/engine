#pragma once

/// @file
/// GlyphAtlas: all the letters of an interface in one image (ADR-0029, section 7).

#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <vector>

#include "Math/Vector.h"
#include "UI/Rect.h"
#include "UI/RowPacker.h"

namespace lattice::ui {
	class Font;

	/// A letter in a GlyphAtlas.
	struct Glyph {
		Rect place;			///< in the image of the atlas, in pixels; empty for a letter that shows nothing, as a space
		math::Vec2 offset;	///< from the pen to the top left corner of the letter: see GlyphImage
	};

	/// One image that holds the letters used so far. Each one is drawn the first time it is asked for, then kept: a text is then
	/// drawn from one image, in one go.
	///
	/// The first pixel, at the top left corner, is always full: a rectangle of one colour uses it as its image, and so needs no other.
	///
	/// It knows nothing of the GPU: whoever sends the image there looks at version().
	class GlyphAtlas {
	public:
		/// @param size of the image, which is a square, in pixels: 1024 holds several thousand letters of 16 pixels.
		explicit GlyphAtlas(std::uint32_t size = 1024);

		/// A letter of this size, in pixels: see Font.
		///
		/// When the image is full, the new letters show nothing; the log says it once.
		/// @param font The same letter of two fonts is not the same: it must stay where it is as long as the atlas is used.
		[[nodiscard]] Glyph glyph(const Font& font, char32_t character, float size);

		/// Of one side of the image, in pixels.
		[[nodiscard]] std::uint32_t size() const noexcept { return _size; }
		/// How much each pixel is covered, from 0 to 255: one byte per pixel, rows from top to bottom.
		[[nodiscard]] std::span<const std::byte> coverage() const noexcept { return _coverage; }
		/// Changes each time the image does. Never 0.
		[[nodiscard]] std::uint64_t version() const noexcept { return _version; }

	private:
		// What makes a letter different from another one.
		struct Key {
			const Font* font;
			char32_t character;
			float size;

			auto operator<=>(const Key&) const = default;
		};

		// Draws a letter and puts it in the image.
		Glyph add(const Font& font, char32_t character, float size);

		std::uint32_t _size;
		std::vector<std::byte> _coverage;
		std::uint64_t _version{ 1 };
		RowPacker _packer;
		std::map<Key, Glyph> _glyphs;
		bool _isFull{ false };	// the log has said it
	};
}
