#pragma once

/// @file
/// Pipeline and ComputePipeline: the pipelines as the D3D12 backend sees them, kept in the device's
/// pools and found by their handles (ADR-0016, section 2; ADR-0022, section 1).

#include <array>
#include <cstdint>

#include <d3d12.h>
#include <wrl/client.h>

#include "RHI/Format.h"
#include "RHI/ShaderFile.h"

namespace lattice::d3d12 {
	/// What the shaders of a pipeline read and write, and the root signature that gives it to them. The
	/// same for draws and for dispatches: the command list checks it before each one.
	struct PipelineBindings {
		/// What the shaders may use: constantSlots root CBVs, parameter i being register bi (ADR-0018,
		/// section 3), then a table for the t registers, one for the samplers (ADR-0020, section 7) and
		/// one for the u registers (ADR-0022, section 4), each one only if it is not empty. Shared with
		/// every pipeline of the same kind and tiers: the device's cache holds one reference, each
		/// pipeline another.
		Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature;

		/// The tier of the root signature: 0, 1, 2, 4 or 8 root CBVs, enough for the highest slot
		/// the shaders read.
		std::uint32_t constantSlots{0};
		/// The size of the table of t registers, textures and buffers: 0, 1, 2, 4, 8, 16 or 24.
		std::uint32_t textureSlots{0};
		/// The size of the table of samplers: 0, 1, 2, 4 or 8.
		std::uint32_t samplerSlots{0};
		/// The size of the table of u registers: 0, 1, 2, 4 or 8. Always 0 for a graphics pipeline.
		std::uint32_t storageSlots{0};

		/// For each slot, the bytes the shaders read there; 0 for a slot they do not read. The
		/// command list checks them before a draw.
		std::array<std::uint32_t, rhi::kMaxConstantBufferSlots> constantSizes{};
		/// The t registers read as textures: bit N for register tN.
		std::uint32_t texturesRead{0};
		/// The ones of texturesRead that are read as cubes.
		std::uint32_t cubesRead{0};
		/// The t registers read as buffers: never one of texturesRead.
		std::uint32_t buffersRead{0};
		/// For each t register of buffersRead, the bytes of one element in the shader.
		std::array<std::uint32_t, rhi::kMaxTextureSlots> bufferStrides{};
		/// The sampler slots the shaders read: bit N for register sN.
		std::uint32_t samplersRead{0};
		/// The u registers used as buffers: bit N for register uN.
		std::uint32_t storageBuffersUsed{0};
		/// The u registers used as textures: never one of storageBuffersUsed.
		std::uint32_t storageTexturesUsed{0};
		/// The ones of storageTexturesUsed that write the faces of a cube.
		std::uint32_t cubesWritten{0};
		/// For each u register of storageBuffersUsed, the bytes of one element in the shader.
		std::array<std::uint32_t, rhi::kMaxStorageSlots> storageStrides{};

		/// The root parameter of the table of t registers, if there is one: after the constants.
		[[nodiscard]] std::uint32_t textureParameter() const noexcept { return constantSlots; }
		/// The root parameter of the table of samplers, if there is one.
		[[nodiscard]] std::uint32_t samplerParameter() const noexcept { return textureParameter() + (textureSlots > 0 ? 1 : 0); }
		/// The root parameter of the table of u registers, if there is one: the last.
		[[nodiscard]] std::uint32_t storageParameter() const noexcept { return samplerParameter() + (samplerSlots > 0 ? 1 : 0); }
	};

	/// A pipeline of the D3D12 backend: what a command list sets before a draw. The device owns
	/// it; the engine only sees its handle.
	struct Pipeline : PipelineBindings {
		/// The shaders, the input layout and the fixed states, compiled once by the driver.
		Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState;
		/// Set with IASetPrimitiveTopology at draw time: the pipeline state only knows the kind of
		/// primitive (triangles), the command list needs the exact layout (a list of triangles).
		D3D_PRIMITIVE_TOPOLOGY topology{D3D_PRIMITIVE_TOPOLOGY_UNDEFINED};
		/// Whether it reads the vertex buffer. If not, its vertex shader makes the vertices from SV_VertexID,
		/// and a draw must start from vertex 0.
		bool readsVertices{ false };
		/// The bytes of one element of the instance buffer it reads; 0: it reads none. The command list
		/// compares it to the buffer set before a draw.
		std::uint32_t instanceStride{ 0 };
		/// The format of the render target it draws into. The command list compares it to the target set
		/// before a draw.
		rhi::Format renderTargetFormat{ rhi::Format::Unknown };
		/// The format of the depth target it draws with; Unknown: drawn without one. The command list
		/// compares it to the target set before a draw.
		rhi::Format depthFormat{ rhi::Format::Unknown };
	};

	/// A compute pipeline of the D3D12 backend: what a command list sets before a dispatch.
	struct ComputePipeline : PipelineBindings {
		/// The compute shader, compiled once by the driver.
		Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState;
	};
}
