#include "Memory/RangeAllocator.h"

#include <algorithm>
#include <iterator>

#include "LatticeAssert.h"

namespace lattice::memory {
	namespace {
		/// How many places to skip from offset to reach a multiple of alignment: 0 if it is one.
		std::uint32_t skipped(std::uint32_t offset, std::uint32_t alignment)
		{
			const std::uint32_t past = offset % alignment;
			return past == 0 ? 0 : alignment - past;
		}
	}

	RangeAllocator::RangeAllocator(std::uint32_t size)
		: _freeCount(size)
	{
		if (size > 0)
			_free.push_back({ 0, size });
	}

	std::optional<std::uint32_t> RangeAllocator::allocate(std::uint32_t count, std::uint32_t alignment)
	{
		LATTICE_ASSERT(count > 0, Core, "RangeAllocator: 0 places asked for");
		LATTICE_ASSERT(alignment > 0, Core, "RangeAllocator: an alignment of 0");
		const auto hole = std::find_if(_free.begin(), _free.end(), [&](const Range& range) {
			const std::uint32_t before = skipped(range.offset, alignment);
			return range.count >= before && range.count - before >= count;	// not before + count, which could overflow
		});
		if (hole == _free.end())
			return std::nullopt;

		// The hole is cut in three: what is skipped, what is taken, what is left.
		const std::uint32_t before = skipped(hole->offset, alignment);
		const std::uint32_t offset = hole->offset + before;
		const Range left{ offset + count, hole->count - before - count };
		if (before > 0) {
			hole->count = before;	// the hole is now what is skipped
			if (left.count > 0)
				_free.insert(std::next(hole), left);
		}
		else if (left.count > 0)
			*hole = left;
		else
			_free.erase(hole);
		_freeCount -= count;
		return offset;
	}

	void RangeAllocator::release(std::uint32_t offset, std::uint32_t count)
	{
		const auto after = std::find_if(_free.begin(), _free.end(), [&](const Range& range) { return range.offset > offset; });
		LATTICE_ASSERT(after == _free.end() || offset + count <= after->offset, Core, "RangeAllocator: places given back twice");
		LATTICE_ASSERT(after == _free.begin() || std::prev(after)->offset + std::prev(after)->count <= offset, Core, "RangeAllocator: places given back twice");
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
