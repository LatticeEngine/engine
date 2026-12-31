#include "Vulkan/Pipeline.h"

#include <array>
#include <cstring>
#include <span>
#include <string_view>
#include <vector>

#include "Logging/Logger.h"
#include "Vulkan/Format.h"

namespace lattice::vulkan {
	namespace {
		/// The bytecode of a shader, as Vulkan takes it: only needed while the pipeline is created.
		class ShaderModule {
		public:
			ShaderModule(const Functions& functions, VkDevice device) : _functions(functions), _device(device) {}
			~ShaderModule() { _functions.vkDestroyShaderModule(_device, _module, nullptr); }	// a null one is ignored
			ShaderModule(const ShaderModule&) = delete;
			ShaderModule& operator=(const ShaderModule&) = delete;

			bool create(const rhi::ShaderBytecode& shader, std::string_view pipeline)
			{
				// Vulkan does not check it, and a driver can crash on anything else, such as the shaders of D3D12.
				constexpr std::uint32_t kSpirvMagic = 0x07230203;
				std::uint32_t magic = 0;
				if (shader.code.size() >= sizeof(magic))
					std::memcpy(&magic, shader.code.data(), sizeof(magic));
				if (magic != kSpirvMagic || shader.code.size() % sizeof(std::uint32_t) != 0)
				{
					LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": a shader is not SPIR-V, load it with Backend::Vulkan", pipeline);
					return false;
				}

				VkShaderModuleCreateInfo info{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
				info.codeSize = shader.code.size();	// in bytes, though pCode is made of 32-bit words
				info.pCode = reinterpret_cast<const std::uint32_t*>(shader.code.data());
				const VkResult result = _functions.vkCreateShaderModule(_device, &info, nullptr, &_module);
				if (result != VK_SUCCESS)
				{
					LATTICE_LOG_ERROR(Renderer, "Could not create a shader of pipeline \"{}\" (VkResult {})", pipeline, static_cast<int>(result));
					_module = VK_NULL_HANDLE;
					return false;
				}
				return true;
			}

			[[nodiscard]] VkPipelineShaderStageCreateInfo stage(VkShaderStageFlagBits stage) const
			{
				VkPipelineShaderStageCreateInfo info{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
				info.stage = stage;
				info.module = _module;
				info.pName = "main";	// the function where it starts
				return info;
			}

		private:
			const Functions& _functions;
			VkDevice _device;
			VkShaderModule _module{ VK_NULL_HANDLE };
		};

		VkCullModeFlags toVulkan(rhi::CullMode mode)
		{
			switch (mode) {
			case rhi::CullMode::None: return VK_CULL_MODE_NONE;
			case rhi::CullMode::Back: return VK_CULL_MODE_BACK_BIT;
			case rhi::CullMode::Front: return VK_CULL_MODE_FRONT_BIT;
			}
			return VK_CULL_MODE_NONE;
		}

		VkCompareOp toVulkan(rhi::DepthCompare compare)
		{
			switch (compare) {
			case rhi::DepthCompare::Greater: return VK_COMPARE_OP_GREATER;
			case rhi::DepthCompare::Equal: return VK_COMPARE_OP_EQUAL;
			case rhi::DepthCompare::Always: return VK_COMPARE_OP_ALWAYS;
			}
			return VK_COMPARE_OP_ALWAYS;
		}

		// How a pixel joins the one already there.
		VkPipelineColorBlendAttachmentState toVulkan(rhi::BlendMode mode)
		{
			VkPipelineColorBlendAttachmentState blend{};
			blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
			if (mode == rhi::BlendMode::Premultiplied)
			{
				blend.blendEnable = VK_TRUE;
				blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
				blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
				blend.colorBlendOp = VK_BLEND_OP_ADD;
				blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
				blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
				blend.alphaBlendOp = VK_BLEND_OP_ADD;
			}
			return blend;
		}
	}

	std::optional<Pipeline> makePipeline(const Instance& instance, const LogicalDevice& device, const rhi::PipelineDesc& desc)
	{
		const Functions& functions = instance.functions();
		const bool hasColor = desc.renderTargetFormat != rhi::Format::Unknown;
		const bool hasDepth = desc.depthFormat != rhi::Format::Unknown;

		const std::array bothShaders{ desc.vertexShader, desc.pixelShader };
		const std::span shaders = std::span(bothShaders).first(desc.pixelShader != nullptr ? 2 : 1);
		const std::optional<rhi::ShaderUses> uses = rhi::usesOf(shaders, desc.name);
		if (!uses)
			return std::nullopt;

		// The shaders.
		ShaderModule vertexShader(functions, device.handle());
		ShaderModule pixelShader(functions, device.handle());
		if (!vertexShader.create(*desc.vertexShader, desc.name) || (desc.pixelShader != nullptr && !pixelShader.create(*desc.pixelShader, desc.name)))
			return std::nullopt;
		std::vector<VkPipelineShaderStageCreateInfo> stages{ vertexShader.stage(VK_SHADER_STAGE_VERTEX_BIT) };
		if (desc.pixelShader != nullptr)
			stages.push_back(pixelShader.stage(VK_SHADER_STAGE_FRAGMENT_BIT));

		// How the vertices are read: the fields, then the buffers they come from.
		Pipeline pipeline;
		pipeline.uses = *uses;
		pipeline.renderTargetFormat = desc.renderTargetFormat;
		pipeline.depthFormat = desc.depthFormat;
		std::vector<VkVertexInputAttributeDescription> attributes;
		attributes.reserve(desc.vertexAttributes.size());
		for (const rhi::VertexAttribute& attribute : desc.vertexAttributes)
		{
			attributes.push_back({ attribute.location, attribute.perInstance ? kInstanceBinding : kVertexBinding, vulkan::toVulkan(attribute.format), attribute.offset });
			if (attribute.perInstance)
				pipeline.instanceStride = desc.instanceStride;
			else {
				pipeline.readsVertices = true;
				pipeline.vertexStride = desc.vertexStride;
			}
		}
		std::vector<VkVertexInputBindingDescription> buffers;
		if (pipeline.readsVertices)
			buffers.push_back({ kVertexBinding, desc.vertexStride, VK_VERTEX_INPUT_RATE_VERTEX });
		if (pipeline.instanceStride != 0)
			buffers.push_back({ kInstanceBinding, desc.instanceStride, VK_VERTEX_INPUT_RATE_INSTANCE });
		VkPipelineVertexInputStateCreateInfo vertexInput{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
		vertexInput.vertexBindingDescriptionCount = static_cast<std::uint32_t>(buffers.size());
		vertexInput.pVertexBindingDescriptions = buffers.data();
		vertexInput.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
		vertexInput.pVertexAttributeDescriptions = attributes.data();

		VkPipelineInputAssemblyStateCreateInfo assembly{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
		assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

		// The rectangles themselves come from the command list: any size of target suits the pipeline.
		VkPipelineViewportStateCreateInfo viewport{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
		viewport.viewportCount = 1;
		viewport.scissorCount = 1;
		constexpr std::array kDynamic{ VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
		VkPipelineDynamicStateCreateInfo dynamic{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
		dynamic.dynamicStateCount = static_cast<std::uint32_t>(kDynamic.size());
		dynamic.pDynamicStates = kDynamic.data();

		VkPipelineRasterizationStateCreateInfo rasterization{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
		rasterization.polygonMode = VK_POLYGON_MODE_FILL;
		rasterization.cullMode = toVulkan(desc.cullMode);
		// As seen on the screen (ADR-0010): the viewport, which is upside down for Vulkan, is already taken into account.
		rasterization.frontFace = VK_FRONT_FACE_CLOCKWISE;
		rasterization.lineWidth = 1.0f;	// of no use here, but 0 is an error

		VkPipelineMultisampleStateCreateInfo multisample{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
		multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

		// All off without a depth target.
		VkPipelineDepthStencilStateCreateInfo depth{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
		depth.depthTestEnable = hasDepth && desc.depthTest;
		depth.depthWriteEnable = hasDepth && desc.depthWrite;
		depth.depthCompareOp = toVulkan(desc.depthCompare);

		const VkPipelineColorBlendAttachmentState target = toVulkan(desc.blendMode);
		VkPipelineColorBlendStateCreateInfo blend{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
		blend.attachmentCount = hasColor ? 1 : 0;
		blend.pAttachments = &target;

		// What it draws into.
		const VkFormat colorFormat = vulkan::toVulkan(desc.renderTargetFormat);
		VkPipelineRenderingCreateInfo rendering{ VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
		rendering.colorAttachmentCount = hasColor ? 1 : 0;
		rendering.pColorAttachmentFormats = &colorFormat;
		rendering.depthAttachmentFormat = vulkan::toVulkan(desc.depthFormat);

		const std::optional<PipelineLayout> layout = createPipelineLayout(instance, device, shaders);
		if (!layout)
			return std::nullopt;
		pipeline.layout = *layout;

		VkGraphicsPipelineCreateInfo info{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
		info.pNext = &rendering;
		info.stageCount = static_cast<std::uint32_t>(stages.size());
		info.pStages = stages.data();
		info.pVertexInputState = &vertexInput;
		info.pInputAssemblyState = &assembly;
		info.pViewportState = &viewport;
		info.pRasterizationState = &rasterization;
		info.pMultisampleState = &multisample;
		info.pDepthStencilState = &depth;
		info.pColorBlendState = &blend;
		info.pDynamicState = &dynamic;
		info.layout = layout->layout;
		const VkResult result = functions.vkCreateGraphicsPipelines(device.handle(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline.pipeline);
		if (result != VK_SUCCESS)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\" (VkResult {})", desc.name, static_cast<int>(result));
			destroyPipelineLayout(instance, device, *layout);
			return std::nullopt;
		}
		return pipeline;
	}

	void destroyPipeline(const Instance& instance, const LogicalDevice& device, const Pipeline& pipeline)
	{
		instance.functions().vkDestroyPipeline(device.handle(), pipeline.pipeline, nullptr);
		destroyPipelineLayout(instance, device, pipeline.layout);
	}

	std::optional<ComputePipeline> makeComputePipeline(const Instance& instance, const LogicalDevice& device, const rhi::ComputePipelineDesc& desc)
	{
		const Functions& functions = instance.functions();
		const std::array shaders{ desc.computeShader };
		const std::optional<rhi::ShaderUses> uses = rhi::usesOf(shaders, desc.name);
		if (!uses)
			return std::nullopt;
		ShaderModule shader(functions, device.handle());
		if (!shader.create(*desc.computeShader, desc.name))
			return std::nullopt;
		const std::optional<PipelineLayout> layout = createPipelineLayout(instance, device, shaders);
		if (!layout)
			return std::nullopt;

		ComputePipeline pipeline;
		pipeline.layout = *layout;
		pipeline.uses = *uses;
		VkComputePipelineCreateInfo info{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
		info.stage = shader.stage(VK_SHADER_STAGE_COMPUTE_BIT);
		info.layout = layout->layout;
		const VkResult result = functions.vkCreateComputePipelines(device.handle(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline.pipeline);
		if (result != VK_SUCCESS)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create compute pipeline \"{}\" (VkResult {})", desc.name, static_cast<int>(result));
			destroyPipelineLayout(instance, device, *layout);
			return std::nullopt;
		}
		return pipeline;
	}

	void destroyComputePipeline(const Instance& instance, const LogicalDevice& device, const ComputePipeline& pipeline)
	{
		instance.functions().vkDestroyPipeline(device.handle(), pipeline.pipeline, nullptr);
		destroyPipelineLayout(instance, device, pipeline.layout);
	}
}
