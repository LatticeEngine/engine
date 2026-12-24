#pragma once

/// @file
/// Pipeline: a pipeline as the D3D12 backend sees it, kept in the device's pool and found by its
/// rhi::PipelineHandle (ADR-0016, section 2).

#include <array>
#include <cstdint>

#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/Format.h"
#include "RHI/ShaderFile.h"

namespace lattice::d3d12 {
	/// A pipeline of the D3D12 backend: what a command list sets before a draw. The device owns
	/// it; the engine only sees its handle.
	struct Pipeline {
		/// What the shaders may read as resources: constantSlots root CBVs, parameter i being
		/// register bi (ADR-0018, section 3), then a table of textureSlots textures and a table of
		/// samplerSlots samplers, each one only if it is not empty (ADR-0020, section 7). Shared with
		/// every pipeline of the same tiers: the device's cache holds one reference, each pipeline
		/// another.
		Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature;
		/// The shaders, the input layout and the fixed states, compiled once by the driver.
		Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState;
		/// Set with IASetPrimitiveTopology at draw time: the pipeline state only knows the kind of
		/// primitive (triangles), the command list needs the exact layout (a list of triangles).
		D3D_PRIMITIVE_TOPOLOGY topology{D3D_PRIMITIVE_TOPOLOGY_UNDEFINED};
		/// The tier of the root signature: 0, 1, 2, 4 or 8 root CBVs, enough for the highest slot
		/// the shaders read.
		std::uint32_t constantSlots{0};
		/// For each slot, the bytes the shaders read there; 0 for a slot they do not read. The
		/// command list checks them before a draw.
		std::array<std::uint32_t, rhi::kMaxConstantBufferSlots> constantSizes{};
		/// The size of the table of textures: 0, 1, 2, 4, 8 or 16.
		std::uint32_t textureSlots{0};
		/// The size of the table of samplers: 0, 1, 2, 4 or 8.
		std::uint32_t samplerSlots{0};
		/// The texture slots the shaders read: bit N for register tN.
		std::uint32_t texturesRead{0};
		/// The sampler slots the shaders read: bit N for register sN.
		std::uint32_t samplersRead{0};

		/// The root parameter of the table of textures, if there is one: after the constants.
		[[nodiscard]] std::uint32_t textureParameter() const noexcept { return constantSlots; }
		/// The root parameter of the table of samplers, if there is one: the last.
		[[nodiscard]] std::uint32_t samplerParameter() const noexcept { return constantSlots + (textureSlots > 0 ? 1 : 0); }
		/// The format of the render target it draws into. The command list compares it to the target set
		/// before a draw.
		rhi::Format renderTargetFormat{ rhi::Format::Unknown };
		/// The format of the depth target it draws with; Unknown: drawn without one. The command list
		/// compares it to the target set before a draw.
		rhi::Format depthFormat{ rhi::Format::Unknown };
	};
}
