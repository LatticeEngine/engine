#include "Renderer/RangeAllocator.h"

#include <algorithm>
#include <iterator>

#include "LatticeAssert.h"

namespace lattice::renderer {
	RangeAllocator::RangeAllocator(std::uint32_t size)
		: _freeCount(size)
	{
		if (size > 0)
			_free.push_back({ 0, size });
	}

	std::optional<std::uint32_t> RangeAllocator::allocate(std::uint32_t count)
	{
		LATTICE_ASSERT(count > 0, Renderer, "RangeAllocator: 0 places asked for");
		const auto hole = std::find_if(_free.begin(), _free.end(), [&](const Range& range) { return range.count >= count; });
		if (hole == _free.end())
			return std::nullopt;

		const std::uint32_t offset = hole->offset;
		hole->offset += count;
		hole->count -= count;
		if (hole->count == 0)
			_free.erase(hole);
		_freeCount -= count;
		return offset;
	}

	void RangeAllocator::release(std::uint32_t offset, std::uint32_t count)
	{
		const auto after = std::find_if(_free.begin(), _free.end(), [&](const Range& range) { return range.offset > offset; });
		LATTICE_ASSERT(after == _free.end() || offset + count <= after->offset, Renderer, "RangeAllocator: places given back twice");
		LATTICE_ASSERT(after == _free.begin() || std::prev(after)->offset + std::prev(after)->count <= offset, Renderer, "RangeAllocator: places given back twice");
		_freeCount += count;

		// Joined to the holes it touches, or small holes would pile up side by side.
		const bool touchesAfter = after != _free.end() && offset + count == after->offset;
		if (after != _free.begin()) {
			const auto before = std::prev(after);
			if (before->offset + before->count == offset) {
				before->count += count;
				if (touchesAfter) {
					before->count += after->count;
					_free.erase(after);
				}
				return;
			}
		}
		if (touchesAfter) {
			after->offset = offset;
			after->count += count;
			return;
		}
		_free.insert(after, { offset, count });
	}
}
