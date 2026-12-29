#include "Vulkan/PipelineLayout.h"

#include <algorithm>

#include "Logging/Logger.h"
#include "RHI/ShaderFile.h"

namespace lattice::vulkan {
	namespace {
		/// The stage of a shader, as a bit: a place can be read by several stages.
		VkShaderStageFlags stageOf(rhi::ShaderStage stage)
		{
			switch (stage) {
			case rhi::ShaderStage::Vertex: return VK_SHADER_STAGE_VERTEX_BIT;
			case rhi::ShaderStage::Pixel: return VK_SHADER_STAGE_FRAGMENT_BIT;
			case rhi::ShaderStage::Compute: return VK_SHADER_STAGE_COMPUTE_BIT;
			}
			return 0;
		}
	}

	VkDescriptorType descriptorTypeOf(rhi::ShaderBindingKind kind)
	{
		switch (kind) {
		// Dynamic: each draw can read another part of the buffer, without a new descriptor.
		case rhi::ShaderBindingKind::ConstantBuffer: return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
		// The shape of a texture is in its view, not here.
		case rhi::ShaderBindingKind::Texture:
		case rhi::ShaderBindingKind::TextureCube: return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
		case rhi::ShaderBindingKind::Sampler: return VK_DESCRIPTOR_TYPE_SAMPLER;
		// Read only or not: the same for Vulkan.
		case rhi::ShaderBindingKind::Buffer:
		case rhi::ShaderBindingKind::StorageBuffer: return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		case rhi::ShaderBindingKind::StorageTexture:
		case rhi::ShaderBindingKind::StorageTextureArray: return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
		}
		return VK_DESCRIPTOR_TYPE_MAX_ENUM;
	}

	std::vector<VkDescriptorSetLayoutBinding> layoutBindings(std::span<const rhi::ShaderBytecode* const> shaders)
	{
		std::vector<VkDescriptorSetLayoutBinding> bindings;
		for (const rhi::ShaderBytecode* const shader : shaders)
		{
			for (const rhi::ShaderBinding& used : shader->bindings)
			{
				const std::uint32_t number = rhi::spirvBinding(used.kind, used.slot);
				const VkShaderStageFlags stage = stageOf(shader->stage);
				const auto found = std::find_if(bindings.begin(), bindings.end(),
					[&](const VkDescriptorSetLayoutBinding& entry) { return entry.binding == number; });
				if (found != bindings.end())
				{
					// Another shader reads the same place: Vulkan wants it once, with both stages.
					found->stageFlags |= stage;
					continue;
				}

				VkDescriptorSetLayoutBinding binding{};
				binding.binding = number;
				binding.descriptorType = descriptorTypeOf(used.kind);
				binding.descriptorCount = 1;	// not an array
				binding.stageFlags = stage;
				bindings.push_back(binding);
			}
		}
		return bindings;
	}

	std::optional<PipelineLayout> createPipelineLayout(const Instance& instance, const LogicalDevice& device,
		std::span<const rhi::ShaderBytecode* const> shaders)
	{
		const Functions& functions = instance.functions();
		PipelineLayout result;

		// First the places. There may be none.
		const std::vector<VkDescriptorSetLayoutBinding> bindings = layoutBindings(shaders);
		VkDescriptorSetLayoutCreateInfo setInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
		result.bindingCount = static_cast<std::uint32_t>(bindings.size());
		setInfo.bindingCount = result.bindingCount;
		setInfo.pBindings = bindings.data();
		const VkResult setCreated = functions.vkCreateDescriptorSetLayout(device.handle(), &setInfo, nullptr, &result.set);
		if (setCreated != VK_SUCCESS)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create a Vulkan descriptor set layout of {} bindings (VkResult {})", bindings.size(), static_cast<int>(setCreated));
			return std::nullopt;
		}

		// Then what the pipeline takes: this set, and no push constants.
		VkPipelineLayoutCreateInfo layoutInfo{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
		layoutInfo.setLayoutCount = 1;
		layoutInfo.pSetLayouts = &result.set;
		const VkResult layoutCreated = functions.vkCreatePipelineLayout(device.handle(), &layoutInfo, nullptr, &result.layout);
		if (layoutCreated != VK_SUCCESS)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create a Vulkan pipeline layout (VkResult {})", static_cast<int>(layoutCreated));
			result.layout = VK_NULL_HANDLE;		// Vulkan does not say what it leaves there
			destroyPipelineLayout(instance, device, result);
			return std::nullopt;
		}
		return result;
	}

	void destroyPipelineLayout(const Instance& instance, const LogicalDevice& device, const PipelineLayout& layout)
	{
		const Functions& functions = instance.functions();
		functions.vkDestroyPipelineLayout(device.handle(), layout.layout, nullptr);
		functions.vkDestroyDescriptorSetLayout(device.handle(), layout.set, nullptr);
	}
}
