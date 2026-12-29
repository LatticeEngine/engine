#pragma once

/// @file
/// What the shaders of a pipeline ask for, as Vulkan wants to know it (ADR-0027, section 7).

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "RHI/Shader.h"
#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"

namespace lattice::vulkan {
	/// The resources a pipeline reads, without saying which ones: the root signature of D3D12, in two objects.
	struct PipelineLayout {
		VkDescriptorSetLayout set{ VK_NULL_HANDLE };	///< the list of the places: "a constant buffer at 0, a texture at 8"
		VkPipelineLayout layout{ VK_NULL_HANDLE };		///< what a pipeline takes: its sets, of which we only have one
		std::uint32_t bindingCount{ 0 };				///< how many places the set has; 0: the shaders read nothing
	};

	/// What Vulkan calls each kind of resource.
	[[nodiscard]] VkDescriptorType descriptorTypeOf(rhi::ShaderBindingKind kind);

	/// The places that these shaders use, each one once: a place that two shaders read has the stages of both.
	[[nodiscard]] std::vector<VkDescriptorSetLayoutBinding> layoutBindings(std::span<const rhi::ShaderBytecode* const> shaders);

	/// Creates the layout of a pipeline with these shaders. Nothing if Vulkan refuses; the reason is in the log.
	/// destroyPipelineLayout() must follow, in the end.
	[[nodiscard]] std::optional<PipelineLayout> createPipelineLayout(const Instance& instance, const LogicalDevice& device,
		std::span<const rhi::ShaderBytecode* const> shaders);
	/// Destroys both objects. One that is VK_NULL_HANDLE is ignored.
	void destroyPipelineLayout(const Instance& instance, const LogicalDevice& device, const PipelineLayout& layout);
}
