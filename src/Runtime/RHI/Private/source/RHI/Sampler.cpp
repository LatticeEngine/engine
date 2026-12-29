#include "RHI/Sampler.h"

#include "Logging/Logger.h"

namespace lattice::rhi {
	bool isValid(const SamplerDesc& desc)
	{
		if (desc.maxAnisotropy < 1 || desc.maxAnisotropy > kMaxAnisotropy)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create a sampler: its maxAnisotropy is {}, it must be from 1 to {}", desc.maxAnisotropy, kMaxAnisotropy);
			return false;
		}
		if (desc.maxAnisotropy > 1 && (desc.filter != Filter::Linear || desc.mipFilter != Filter::Linear))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create a sampler: maxAnisotropy above 1 needs both filters to be Linear");
			return false;
		}

		// Written this way, what is not a number is refused too: never equal to itself, it would make a new
		// sampler at each call.
		if (!(desc.mipBias >= -kMaxMipBias && desc.mipBias <= kMaxMipBias))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create a sampler: its mipBias is {}, it must be from {} to {}", desc.mipBias, -kMaxMipBias, kMaxMipBias);
			return false;
		}
		return true;
	}
}
