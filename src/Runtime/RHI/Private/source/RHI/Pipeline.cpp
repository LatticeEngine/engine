#include "RHI/Pipeline.h"

#include <cstdint>

#include "Logging/Logger.h"

namespace lattice::rhi {
	bool isValid(const PipelineDesc& desc)
	{
		const bool hasDepth = desc.depthFormat != Format::Unknown;
		const bool hasColor = desc.renderTargetFormat != Format::Unknown;
		if (!hasColor && !hasDepth)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": renderTargetFormat is Unknown (SwapChain::format() for the back buffer), and so is depthFormat: it draws into nothing", desc.name);
			return false;
		}

		// Without a colour, the depth can be written without a pixel shader.
		if (!desc.vertexShader || (hasColor && !desc.pixelShader))
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": it needs a vertex shader and a pixel shader", desc.name);
			return false;
		}

		if ((desc.pixelShader && desc.pixelShader->stage != ShaderStage::Pixel) || desc.vertexShader->stage != ShaderStage::Vertex)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": a shader is not of its stage (vertexShader must be a vertex shader, pixelShader a pixel shader)", desc.name);
			return false;
		}

		if (hasDepth && desc.depthFormat != Format::D32Float)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": depthFormat must be D32Float, or Unknown to draw without a depth target", desc.name);
			return false;
		}

		if (hasDepth && desc.depthWrite && !desc.depthTest)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": depthWrite needs depthTest, no depth is written when the test is off", desc.name);
			return false;
		}

		if (!hasColor && desc.blendMode != BlendMode::Replace)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": blendMode needs a colour target, renderTargetFormat is Unknown", desc.name);
			return false;
		}

		std::uint32_t locations = 0;	// bit N: location N is taken
		for (const VertexAttribute& attribute : desc.vertexAttributes)
		{
			if (attribute.location >= kMaxVertexAttributes)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": a vertex attribute has location {}, the last one is {}", desc.name, attribute.location, kMaxVertexAttributes - 1);
				return false;
			}
			if ((locations >> attribute.location & 1) != 0)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": two vertex attributes have location {}", desc.name, attribute.location);
				return false;
			}
			locations |= 1u << attribute.location;

			if (attribute.format == Format::Unknown)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": vertex attribute {} has no format", desc.name, attribute.location);
				return false;
			}
			if (attribute.perInstance && desc.instanceStride == 0)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": attribute {} is read once per instance, and instanceStride is 0", desc.name, attribute.location);
				return false;
			}
			if (!attribute.perInstance && desc.vertexStride == 0)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": attribute {} is read once per vertex, and vertexStride is 0", desc.name, attribute.location);
				return false;
			}
		}
		return true;
	}

	bool isValid(const ComputePipelineDesc& desc)
	{
		if (!desc.computeShader || desc.computeShader->stage != ShaderStage::Compute)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create compute pipeline \"{}\": it needs a compute shader", desc.name);
			return false;
		}
		return true;
	}
}
