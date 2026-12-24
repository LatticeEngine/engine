#pragma once

/// @file
/// Sampler: a sampler as the D3D12 backend sees it, kept in the device's pool and found by its
/// rhi::SamplerHandle (ADR-0020, section 3).

#include <d3d12.h>

#include "RHI/Sampler.h"

namespace lattice::d3d12 {
	/// A sampler of the D3D12 backend. D3D12 has no sampler object, only descriptors in a heap: this
	/// holds what they are written from.
	struct Sampler {
		rhi::SamplerDesc desc;			///< the one asked for, to find the sampler again
		D3D12_SAMPLER_DESC native{};	///< the same for D3D12
	};
}
