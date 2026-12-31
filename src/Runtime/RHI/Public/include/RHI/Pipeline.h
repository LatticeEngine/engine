#pragma once

/// @file
/// Pipelines: the shaders and the fixed states of a draw, gathered in one object built once
/// (ADR-0016, section 1), described by a PipelineDesc and created by Device::createPipeline. And
/// compute pipelines, which have a shader and nothing else (ADR-0022, section 1).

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

	/// Which triangles are not drawn, by the side they show. A triangle shows its front when its
	/// vertices appear clockwise (ADR-0010), whatever the backend.
	enum class CullMode : std::uint8_t {
		None = 0,	///< draw them all
		Back = 1,	///< skip the ones seen from the back: never visible on a closed object
		Front = 2	///< skip the ones seen from the front
	};

	/// The most attributes a pipeline can have: every GPU that runs Vulkan accepts 16.
	inline constexpr std::uint32_t kMaxVertexAttributes = 16;

	/// One field of a vertex, or of an instance, as the vertex shader reads it.
	struct VertexAttribute {
		/// Which input of the shader: N is ATTRIBUTEN in HLSL, under kMaxVertexAttributes. A number, since
		/// Vulkan knows no names; what it means is in the name of the variable (ADR-0027, section 3).
		std::uint32_t location{0};
		Format format{Format::Unknown};		///< its type: RGB32Float for a float3
		std::uint32_t offset{0};			///< in bytes from the start of the vertex: offsetof(Vertex, field)
		/// Read from the instance buffer (CommandList::setInstanceBuffer), once per instance, and not from
		/// the vertex buffer. offset is then from the start of the instance (ADR-0022, section 6).
		bool perInstance{ false };
	};

	/// Which pixels the depth test keeps.
	enum class DepthCompare : std::uint8_t {
		Greater = 0,	///< the ones closer than what is already drawn: with reversed-Z, a greater depth is closer
		Equal = 1,		///< the ones at exactly the same depth: to draw again what a first pass has kept (ADR-0023, section 3)
		Always = 2		///< all of them: to write a depth whatever is there, as when a part of a target is cleared (ADR-0024, section 4)
	};

	/// What becomes of the colour that is already there when a pixel is drawn over it (ADR-0029, section 7).
	enum class BlendMode : std::uint8_t {
		Replace = 0,		///< the new colour takes its place, alpha included
		/// The new one is laid over it, as a tinted glass: `new + old * (1 - new alpha)`, for the four channels. The shader
		/// gives a colour already multiplied by its alpha: a red at 50 % is (0.5, 0, 0, 0.5).
		Premultiplied = 1
	};

	/// Everything needed to create a pipeline.
	struct PipelineDesc {
		const ShaderBytecode* vertexShader{nullptr};		///< from loadShader(); must be a vertex shader
		const ShaderBytecode* pixelShader{nullptr};			///< from loadShader(); must be a pixel shader. Optional without a colour target: only the depth is then written
		std::span<const VertexAttribute> vertexAttributes;	///< the fields of a vertex, one for each input of the vertex shader; their locations tell which
		std::uint32_t vertexStride{0};						///< size of one vertex in bytes (Vulkan needs it in the pipeline); must not be 0 if an attribute is not perInstance
		std::uint32_t instanceStride{ 0 };					///< the same for one instance; must not be 0 if an attribute is perInstance, ignored if none is
		PrimitiveTopology topology{PrimitiveTopology::TriangleList};
		Format renderTargetFormat{Format::Unknown};			///< the format drawn into: SwapChain::format() for the back buffer. Unknown: no colour target, for a pass that only writes depth, and depthFormat is then needed (ADR-0023, section 8)
		Format depthFormat{ Format::Unknown };				///< of the depth target drawn with; Unknown: drawn without one, and depthTest and depthWrite are ignored
		bool depthTest{ true };								///< hide the pixels depthCompare does not keep: by default, the ones behind what is already drawn (ADR-0019, section 4)
		bool depthWrite{ true };							///< record the depth of the pixels drawn, to hide what comes behind them; needs depthTest
		DepthCompare depthCompare{ DepthCompare::Greater };	///< what the depth test keeps; ignored without it
		CullMode cullMode{ CullMode::Back };					///< the side of the triangles that is not drawn
		BlendMode blendMode{ BlendMode::Replace };			///< how the colour drawn joins the one already there; anything but Replace needs a colour target
		std::string_view name;								///< shown by PIX and RenderDoc (ADR-0016, section 7); optional
	};

	/// Whether a pipeline can be created from desc: the rules above that need no look at what the shaders read, the same for
	/// all the backends. Logs what is wrong. For the backends.
	[[nodiscard]] bool isValid(const PipelineDesc& desc);

	/// Everything needed to create a compute pipeline, with Device::createComputePipeline.
	struct ComputePipelineDesc {
		const ShaderBytecode* computeShader{nullptr};	///< from loadShader(); must be a compute shader
		std::string_view name;							///< shown by PIX and RenderDoc; optional
	};

	/// The same for a compute pipeline.
	[[nodiscard]] bool isValid(const ComputePipelineDesc& desc);
}
