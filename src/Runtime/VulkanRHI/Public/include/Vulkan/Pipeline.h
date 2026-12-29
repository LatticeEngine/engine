#pragma once

/// @file
/// What a rhi::PipelineHandle stands for in the Vulkan backend.

#include <cstdint>
#include <optional>

#include "RHI/Format.h"
#include "RHI/Handle.h"
#include "RHI/Pipeline.h"
#include "RHI/Pool.h"
#include "RHI/ShaderUses.h"
#include "Vulkan/PipelineLayout.h"

namespace lattice::vulkan {
	/// The shaders and the fixed settings of a draw, compiled once by the driver. The device owns it; the engine only sees
	/// its handle.
	struct Pipeline {
		VkPipeline pipeline{ VK_NULL_HANDLE };
		PipelineLayout layout;
		rhi::ShaderUses uses;									///< what a draw must give to its shaders
		rhi::Format renderTargetFormat{ rhi::Format::Unknown };	///< that the render target must have
		rhi::Format depthFormat{ rhi::Format::Unknown };		///< that the depth target must have; Unknown: drawn without one
		bool readsVertices{ false };							///< whether it reads the vertex buffer
		std::uint32_t vertexStride{ 0 };						///< of the vertex buffer it reads; 0: it reads none
		std::uint32_t instanceStride{ 0 };						///< of the instance buffer it reads; 0: it reads none
	};

	/// The pipelines of a device, found by their handle.
	using Pipelines = rhi::Pool<rhi::PipelineTag, Pipeline>;

	/// The number of the vertex buffer and of the instance buffer, in the pipelines and in the commands.
	inline constexpr std::uint32_t kVertexBinding = 0;
	inline constexpr std::uint32_t kInstanceBinding = 1;

	/// Creates a pipeline. Nothing if Vulkan refuses; the reason is in the log. destroyPipeline() must follow, in the end.
	/// @pre rhi::isValid(desc).
	[[nodiscard]] std::optional<Pipeline> makePipeline(const Instance& instance, const LogicalDevice& device, const rhi::PipelineDesc& desc);
	/// Destroys it at once: the GPU must be done with it.
	void destroyPipeline(const Instance& instance, const LogicalDevice& device, const Pipeline& pipeline);

	/// A compute shader, compiled once by the driver. No fixed settings: it draws nothing.
	struct ComputePipeline {
		VkPipeline pipeline{ VK_NULL_HANDLE };
		PipelineLayout layout;
		rhi::ShaderUses uses;		///< what a dispatch must give to its shader
	};

	/// The compute pipelines of a device, found by their handle.
	using ComputePipelines = rhi::Pool<rhi::ComputePipelineTag, ComputePipeline>;

	/// Creates a compute pipeline. Nothing if Vulkan refuses; the reason is in the log. destroyComputePipeline() must follow, in
	/// the end.
	/// @pre rhi::isValid(desc).
	[[nodiscard]] std::optional<ComputePipeline> makeComputePipeline(const Instance& instance, const LogicalDevice& device, const rhi::ComputePipelineDesc& desc);
	/// Destroys it at once: the GPU must be done with it.
	void destroyComputePipeline(const Instance& instance, const LogicalDevice& device, const ComputePipeline& pipeline);
}
