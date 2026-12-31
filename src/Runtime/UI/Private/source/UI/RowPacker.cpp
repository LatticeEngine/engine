#include "UI/RowPacker.h"

#include <algorithm>

namespace lattice::ui {
	RowPacker::RowPacker(std::uint32_t width, std::uint32_t height) noexcept
		: _width(width), _height(height)
	{
	}

	std::optional<PackedPlace> RowPacker::add(std::uint32_t width, std::uint32_t height) noexcept
	{
		if (width > _width || height > _height)
			return std::nullopt;

		// Tried on copies: an image that is refused changes nothing.
		std::uint32_t x = _x;
		std::uint32_t y = _y;
		std::uint32_t rowHeight = _rowHeight;
		if (x + width > _width)
		{
			x = 0;
			y += rowHeight + kGap;
			rowHeight = 0;
		}
		if (y + height > _height)
			return std::nullopt;

		_x = x + width + kGap;
		_y = y;
		_rowHeight = std::max(rowHeight, height);
		return PackedPlace{ x, y };
	}
}
