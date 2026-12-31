#include "UI/DrawList.h"

#include <cmath>
#include <cstdint>

#include "Text/Utf8.h"
#include "UI/Font.h"
#include "UI/GlyphAtlas.h"

namespace lattice::ui {
	void DrawList::begin(const math::Vec2& size)
	{
		_vertices.clear();
		_indices.clear();
		_commands.clear();
		_clips.clear();

		_clips.push_back({ 0.0f, 0.0f, size.x, size.y });
	}

	void DrawList::pushClip(const Rect& rect)
	{
		_clips.push_back(intersection(rect, _clips.back()));
	}

	void DrawList::popClip()
	{
		_clips.pop_back();
	}

	void DrawList::addRect(const Rect& rect, const math::Vec4& color)
	{
		addQuad(rect, { 0.5f, 0.5f, 0.0f, 0.0f }, color);
	}

	void DrawList::addImage(const Rect& rect, rhi::TextureHandle texture, const math::Vec4& color)
	{
		if (!texture.isNull())
			addQuad(rect, { 0.0f, 0.0f, 1.0f, 1.0f }, color, texture);
	}

	float DrawList::addText(GlyphAtlas& atlas, const Font& font, std::string_view text, const math::Vec2& position, float size, const math::Vec4& color)
	{
		const float baseline = std::round(position.y + font.ascent(size));
		float pen = 0.0f;	// from the start of the text
		char32_t previous = 0;
		while (!text.empty())
		{
			const char32_t character = text::takeCharacter(text);
			if (previous != 0)
				pen += font.kerning(previous, character, size);

			const Glyph glyph = atlas.glyph(font, character, size);
			addQuad({ std::round(position.x + pen) + glyph.offset.x, baseline + glyph.offset.y, glyph.place.width, glyph.place.height }, glyph.place, color);

			pen += font.advance(character, size);
			previous = character;
		}
		return pen;
	}

	void DrawList::addQuad(const Rect& rect, const Rect& image, const math::Vec4& color, rhi::TextureHandle texture)
	{
		const Rect& clip = _clips.back();
		if (!(color.w > 0.0f) || intersection(rect, clip).isEmpty())	// it cannot be seen
			return;

		if (_commands.empty() || _commands.back().clip != clip || !(_commands.back().image == texture))
			_commands.push_back({ clip, static_cast<std::uint32_t>(_indices.size()), 0, texture });
		_commands.back().indexCount += 6;

		const math::Vec4 premultiplied(color.x * color.w, color.y * color.w, color.z * color.w, color.w);
		const float right = rect.x + rect.width;
		const float bottom = rect.y + rect.height;
		const float imageRight = image.x + image.width;
		const float imageBottom = image.y + image.height;

		const auto first = static_cast<std::uint32_t>(_vertices.size());
		_vertices.push_back({ { rect.x, rect.y }, premultiplied, { image.x, image.y } });
		_vertices.push_back({ { right, rect.y }, premultiplied, { imageRight, image.y } });
		_vertices.push_back({ { right, bottom }, premultiplied, { imageRight, imageBottom } });
		_vertices.push_back({ { rect.x, bottom }, premultiplied, { image.x, imageBottom } });

		_indices.push_back(first + 0);
		_indices.push_back(first + 1);
		_indices.push_back(first + 2);

		_indices.push_back(first + 0);
		_indices.push_back(first + 2);
		_indices.push_back(first + 3);
	}
}
