#include "UI/GlyphAtlas.h"

#include <algorithm>
#include <optional>

#include "Logging/Logger.h"
#include "UI/Font.h"

namespace lattice::ui {
	GlyphAtlas::GlyphAtlas(std::uint32_t size)
		: _size(size), _coverage(std::size_t{ size } * size), _packer(size, size)
	{
		// The first place given is the top left corner.
		if (_packer.add(1, 1))
			_coverage[0] = std::byte{ 255 };
	}

	Glyph GlyphAtlas::glyph(const Font& font, char32_t character, float size)
	{
		const Key key{ &font, character, size };
		if (const auto found = _glyphs.find(key); found != _glyphs.end())
			return found->second;

		// Kept even if there was no room, or it would be drawn again each frame.
		const Glyph glyph = add(font, character, size);
		_glyphs.emplace(key, glyph);
		return glyph;
	}

	Glyph GlyphAtlas::add(const Font& font, char32_t character, float size)
	{
		const GlyphImage image = font.draw(character, size);
		if (image.coverage.empty())
			return {};

		const std::optional<PackedPlace> place = _packer.add(image.width, image.height);
		if (!place)
		{
			if (!_isFull)
				LATTICE_LOG_ERROR(Core, "The image of the letters is full ({} x {} pixels): the new ones are not shown", _size, _size);
			_isFull = true;
			return {};
		}

		for (std::uint32_t row = 0; row < image.height; ++row)
		{
			const auto from = image.coverage.begin() + static_cast<std::ptrdiff_t>(std::size_t{ row } * image.width);
			const auto to = _coverage.begin() + static_cast<std::ptrdiff_t>(std::size_t{ place->y + row } * _size + place->x);
			std::copy_n(from, image.width, to);
		}
		++_version;

		Glyph glyph;
		glyph.place = { static_cast<float>(place->x), static_cast<float>(place->y), static_cast<float>(image.width), static_cast<float>(image.height) };
		glyph.offset = { static_cast<float>(image.x), static_cast<float>(image.y) };
		return glyph;
	}
}
