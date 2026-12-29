#include "Vulkan/ConstantAllocator.h"

#include "Logging/Logger.h"

namespace lattice::vulkan {
	ConstantAllocator::~ConstantAllocator()
	{
		for (const Buffer& page : _current)
			destroyBuffer(_instance, _device, _memory, page);
		for (const Retired& retired : _retired)
			destroyBuffer(_instance, _device, _memory, retired.page);
		for (const Buffer& page : _free)
			destroyBuffer(_instance, _device, _memory, page);
	}

	std::optional<ConstantAllocator::Allocation> ConstantAllocator::allocate(std::uint32_t size)
	{
		if (size == 0) {
			LATTICE_LOG_ERROR(Renderer, "Could not allocate constants: their size is 0");
			return std::nullopt;
		}
		if (size > kMaxAllocation) {
			LATTICE_LOG_ERROR(Renderer, "Could not allocate {} bytes of constants: a constant buffer is at most {} bytes", size, kMaxAllocation);
			return std::nullopt;
		}

		// The next multiple of kAlignment, a power of two.
		const std::uint32_t aligned = (size + kAlignment - 1) & ~(kAlignment - 1);
		if (_current.empty() || _offset + aligned > kPageSize) {
			if (!_free.empty()) {
				_current.push_back(_free.back());
				_free.pop_back();
			}
			else {
				const std::optional<Buffer> page = makeBuffer(_instance, _card, _device, _memory, kPageSize, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, MemoryUse::Upload);
				if (!page)
					return std::nullopt;	// makeBuffer logged why
				_current.push_back(*page);
			}
			_offset = 0;
		}

		const Buffer& page = _current.back();
		const Allocation allocation{ page.allocation.mapped + _offset, page.buffer, _offset };
		_offset += aligned;
		return allocation;
	}

	void ConstantAllocator::retire(std::uint64_t frame)
	{
		for (const Buffer& page : _current)
			_retired.push_back({ page, frame });
		_current.clear();
		_offset = 0;
	}

	void ConstantAllocator::releaseCompleted(std::uint64_t frame)
	{
		std::erase_if(_retired, [&](const Retired& retired) {
			if (retired.frame > frame)
				return false;
			_free.push_back(retired.page);
			return true;
		});
	}
}
