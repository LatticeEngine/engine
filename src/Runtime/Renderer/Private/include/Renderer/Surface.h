#pragma once

/// @file
/// Surface: a compiled surface shader, shared by the materials made from it (ADR-0021, section 5).

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "RHI/Handle.h"
#include "RHI/Pipeline.h"
#include "RHI/Shader.h"

namespace lattice::renderer {
	/// One pipeline per side of the triangles that can be hidden: the place of each is its rhi::CullMode.
	using SidePipelines = std::array<rhi::PipelineHandle, 3>;

	/// A texture or a sampler of a surface.
	struct SurfaceResource {
		std::string name;			///< as written in the HLSL
		std::uint32_t slot{ 0 };	///< 2 for t2 or s2
	};

	/// What the materials of one surface have in common. Owned by the Renderer, which never moves it.
	struct Surface {
		std::string name;				///< "Crate" for Crate.surface.hlsl
		SidePipelines pipelines;
		std::uint32_t valuesSize{ 0 };	///< bytes of the cbuffer Material; 0 without one
		std::vector<rhi::ShaderMember> values;	///< the members of the cbuffer Material
		std::vector<SurfaceResource> textures;
		std::vector<SurfaceResource> samplers;
		rhi::TextureHandle defaultTexture;	///< for the textures a material does not set
		rhi::SamplerHandle defaultSampler;	///< for the samplers a material does not set
	};

	/// Fills the values, the textures and the samplers of surface from what its pixel shader reads. The
	/// resources of the engine are left out.
	void readBindings(Surface& surface, const std::vector<rhi::ShaderBinding>& bindings);
}
