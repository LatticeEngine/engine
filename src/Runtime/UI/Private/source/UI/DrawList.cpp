#include "UI/DrawList.h"

#include <algorithm>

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

	DrawCommand* DrawList::commandFor(const Rect& bounds, float alpha, rhi::TextureHandle texture)
	{
		const Rect& clip = _clips.back();
		if (!(alpha > 0.0f) || intersection(bounds, clip).isEmpty())	// it cannot be seen
			return nullptr;
		if (_commands.empty() || _commands.back().clip != clip || !(_commands.back().image == texture))
			_commands.push_back({ clip, static_cast<std::uint32_t>(_indices.size()), 0, texture });
		return &_commands.back();
	}

	void DrawList::addTriangle(const math::Vec2& a, const math::Vec2& b, const math::Vec2& c, const math::Vec4& color)
	{
		// Twice its area, above 0 when it is clockwise on the screen, where y goes down.
		const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
		if (!(std::abs(area) > 0.0f))
			return;
		const float left = std::min({ a.x, b.x, c.x });
		const float top = std::min({ a.y, b.y, c.y });
		DrawCommand* const command = commandFor({ left, top, std::max({ a.x, b.x, c.x }) - left, std::max({ a.y, b.y, c.y }) - top }, color.w, {});
		if (command == nullptr)
			return;
		command->indexCount += 3;

		const math::Vec4 premultiplied(color.x * color.w, color.y * color.w, color.z * color.w, color.w);
		const auto first = static_cast<std::uint32_t>(_vertices.size());
		_vertices.push_back({ a, premultiplied });
		_vertices.push_back({ area > 0.0f ? b : c, premultiplied });
		_vertices.push_back({ area > 0.0f ? c : b, premultiplied });
		for (std::uint32_t i = 0; i < 3; ++i)
			_indices.push_back(first + i);
	}

	void DrawList::addLine(const math::Vec2& from, const math::Vec2& to, float thickness, const math::Vec4& color)
	{
		const float x = to.x - from.x;
		const float y = to.y - from.y;
		const float length = std::sqrt(x * x + y * y);
		if (!(length > 0.0f))
			return;
		// Half of the thickness, across the line.
		const math::Vec2 side(-y / length * thickness / 2.0f, x / length * thickness / 2.0f);
		const math::Vec2 a(from.x + side.x, from.y + side.y);
		const math::Vec2 b(to.x + side.x, to.y + side.y);
		const math::Vec2 c(to.x - side.x, to.y - side.y);
		const math::Vec2 d(from.x - side.x, from.y - side.y);
		addTriangle(a, b, c, color);
		addTriangle(a, c, d, color);
	}

	void DrawList::addQuad(const Rect& rect, const Rect& image, const math::Vec4& color, rhi::TextureHandle texture)
	{
		DrawCommand* const command = commandFor(rect, color.w, texture);
		if (command == nullptr)
			return;
		command->indexCount += 6;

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
