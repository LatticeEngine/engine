#pragma once

/// @file
/// Pipeline: a pipeline as the D3D12 backend sees it, kept in the device's pool and found by its
/// rhi::PipelineHandle (ADR-0016, section 2).

#include <d3d12.h>
#include <wrl/client.h>

namespace lattice::d3d12 {
	/// A pipeline of the D3D12 backend: what a command list sets before a draw. The device owns
	/// it; the engine only sees its handle.
	struct Pipeline {
		/// What the shaders may read as resources (constant buffers, textures). Empty for now: the
		/// binding model has its own ADR to come (ADR-0017, section 6).
		Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature;
		/// The shaders, the input layout and the fixed states, compiled once by the driver.
		Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState;
		/// Set with IASetPrimitiveTopology at draw time: the pipeline state only knows the kind of
		/// primitive (triangles), the command list needs the exact layout (a list of triangles).
		D3D_PRIMITIVE_TOPOLOGY topology{D3D_PRIMITIVE_TOPOLOGY_UNDEFINED};
	};
}
