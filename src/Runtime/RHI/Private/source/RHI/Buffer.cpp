#include "RHI/Buffer.h"

#include <cstdint>

#include "Logging/Logger.h"

namespace lattice::rhi {
	bool isValid(const BufferDesc& desc)
	{
		if (desc.size == 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create buffer \"{}\": its size is 0", desc.name);
			return false;
		}

		if (desc.usage == BufferUsage::Index && desc.stride != 2 && desc.stride != 4)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create index buffer \"{}\": its stride is {} bytes, an index is 2 or 4", desc.name, desc.stride);
			return false;
		}

		const bool isStorage = desc.usage == BufferUsage::Storage;
		if (isStorage && (desc.stride == 0 || desc.stride % 4 != 0 || desc.stride > kMaxStorageStride))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create storage buffer \"{}\": its stride is {} bytes, it must be a multiple of 4, from 4 to {}", desc.name, desc.stride, kMaxStorageStride);
			return false;
		}
		if (isStorage && desc.size % desc.stride != 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create storage buffer \"{}\": {} bytes is not a whole number of elements of {} bytes", desc.name, desc.size, desc.stride);
			return false;
		}

		if (desc.size > UINT32_MAX)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create buffer \"{}\": {} bytes, more than the 4 GB a buffer view can address", desc.name, desc.size);
			return false;
		}

		return true;
	}

	bool canWrite(BufferHandle buffer, BufferUsage usage, std::uint64_t bufferSize, std::uint64_t offset, std::uint64_t size)
	{
		if (usage == BufferUsage::Storage)
		{
			LATTICE_LOG_ERROR(Renderer, "writeBuffer into a storage buffer (slot {}): use CommandList::updateBuffer", buffer.index);
			return false;
		}
		if (size == 0)
			return true;
		// Without an addition, which could go past the largest number and come back to 0.
		if (size > bufferSize || offset > bufferSize - size)
		{
			LATTICE_LOG_ERROR(Renderer, "Write of {} bytes at {} in a buffer of {} bytes (slot {})", size, offset, bufferSize, buffer.index);
			return false;
		}
		return true;
	}

	bool canCopyPart(BufferHandle buffer, BufferUsage usage, std::uint64_t bufferSize, std::uint32_t offset, std::uint64_t size, std::string_view verb)
	{
		if (usage != BufferUsage::Storage)
		{
			LATTICE_LOG_ERROR(Renderer, "{} of a buffer that is not a storage buffer (slot {})", verb, buffer.index);
			return false;
		}
		// In 64 bits: the sum of two large 32-bit numbers would wrap around and pass the check.
		if (size == 0 || offset + size > bufferSize)
		{
			LATTICE_LOG_ERROR(Renderer, "{} of {} bytes at byte {} of a buffer of {} bytes (slot {})", verb, size, offset, bufferSize, buffer.index);
			return false;
		}
		return true;
	}
}
