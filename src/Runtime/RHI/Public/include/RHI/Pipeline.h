#pragma once

/// @file
/// Pipelines: the shaders and the fixed states of a draw, gathered in one object built once
/// (ADR-0016, section 1), described by a PipelineDesc and created by Device::createPipeline.

#include <cstdint>
#include <span>
#include <string_view>

#include "RHI/Format.h"
#include "RHI/Shader.h"

namespace lattice::rhi {
	/// How the vertices are joined into primitives.
	enum class PrimitiveTopology : std::uint8_t {
		TriangleList = 0	///< every 3 vertices make one triangle
	};

	/// One field of a vertex, as the vertex shader reads it.
	struct VertexAttribute {
		std::string_view semantic;			///< the HLSL semantic of the shader's input: "POSITION", "COLOR"
		Format format{Format::Unknown};		///< its type: RGB32Float for a float3
		std::uint32_t offset{0};			///< in bytes from the start of the vertex: offsetof(Vertex, field)
	};

	/// Everything needed to create a pipeline. Blend, depth and rasterizer states are fixed for
	/// now (no blending, no depth test, no culling); they will join the desc when they are needed.
	struct PipelineDesc {
		const ShaderBytecode* vertexShader{nullptr};		///< from loadShader(); must be a vertex shader
		const ShaderBytecode* pixelShader{nullptr};			///< from loadShader(); must be a pixel shader
		std::span<const VertexAttribute> vertexAttributes;	///< the fields of a vertex, in the shader's order
		std::uint32_t vertexStride{0};						///< size of one vertex in bytes (Vulkan needs it in the pipeline)
		PrimitiveTopology topology{PrimitiveTopology::TriangleList};
		Format renderTargetFormat{Format::Unknown};			///< the format drawn into: SwapChain::format() for the back buffer
		std::string_view name;								///< shown by PIX and RenderDoc (ADR-0016, section 7); optional
	};
}
