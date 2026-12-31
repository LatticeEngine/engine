#include "UI/DrawList.h"

#include <cstdint>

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
		const Rect& clip = _clips.back();
		if (!(color.w > 0.0f) || intersection(rect, clip).isEmpty())	// it cannot be seen
			return;

		if (_commands.empty() || _commands.back().clip != clip)
			_commands.push_back({ clip, static_cast<std::uint32_t>(_indices.size()), 0 });
		_commands.back().indexCount += 6;

		const math::Vec4 premultiplied(color.x * color.w, color.y * color.w, color.z * color.w, color.w);
		const float right = rect.x + rect.width;
		const float bottom = rect.y + rect.height;

		const auto first = static_cast<std::uint32_t>(_vertices.size());
		_vertices.push_back({ { rect.x, rect.y }, premultiplied });
		_vertices.push_back({ { right, rect.y }, premultiplied });
		_vertices.push_back({ { right, bottom }, premultiplied });
		_vertices.push_back({ { rect.x, bottom }, premultiplied });

		_indices.push_back(first + 0);
		_indices.push_back(first + 1);
		_indices.push_back(first + 2);

		_indices.push_back(first + 0);
		_indices.push_back(first + 2);
		_indices.push_back(first + 3);
	}
}
