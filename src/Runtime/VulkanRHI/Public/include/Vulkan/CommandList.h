#pragma once

/// @file
/// The commands sent to the graphics card (ADR-0027, section 7).

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "Math/Vector.h"
#include "RHI/BufferStates.h"
#include "RHI/CommandList.h"
#include "RHI/Device.h"
#include "Vulkan/Buffer.h"
#include "Vulkan/DescriptorPools.h"
#include "Vulkan/Instance.h"
#include "Vulkan/LogicalDevice.h"
#include "Vulkan/Pipeline.h"

namespace lattice::vulkan {
	class Device;

	/// A list of commands, written in full, then sent to a queue at once. As a command list of D3D12 with its allocator:
	/// Vulkan calls them a command buffer and its pool.
	class CommandList final : public rhi::CommandList {
	public:
		/// Creates a list for the queues of a family (PhysicalDevice::families): it can only be sent to one of them.
		/// Returns nullptr if it cannot; the reason is in the log.
		/// @param queue What queue() answers. The family alone does not say it: some cards have only one.
		/// @param owner Where to find the resources of the RHI. It must live longer than the list. nullptr: the list knows none.
		[[nodiscard]] static std::unique_ptr<CommandList> create(const Instance& instance, const LogicalDevice& device, std::uint32_t family,
			rhi::QueueType queue = rhi::QueueType::Graphics, Device* owner = nullptr);
		/// Destroys it. The GPU must have finished it; the device must still be there.
		~CommandList() override;
		// Not copied: two objects would destroy the same pools.
		CommandList(const CommandList&) = delete;
		CommandList& operator=(const CommandList&) = delete;

		/// Starts recording, once per frame at most: the GPU can still read what the frame before recorded, and
		/// Device::beginFrame() only waits for the one kFramesInFlight frames ago, whose commands are forgotten here.
		void begin() override;
		/// Stops recording. The list can then be sent, once.
		void end() override;

		/// It logs an error, and does nothing, if texture was not created for these states.
		void barrier(rhi::TextureHandle texture, rhi::ResourceState before, rhi::ResourceState after) override;
		/// The texture must be in the state RenderTarget.
		void clearRenderTarget(rhi::TextureHandle target, const math::Vec4& color) override;
		/// The texture must be in the state DepthWrite.
		void clearDepth(rhi::TextureHandle texture) override;

		// Drawing. Vulkan wants it between two calls, vkCmdBeginRendering and vkCmdEndRendering, which the RHI does not have:
		// the first draw or clear makes the first one, and what Vulkan refuses in between, as a barrier or a copy, the other.

		/// If the two do not have the same size, only the area that both have is drawn.
		void setRenderTarget(rhi::TextureHandle target, rhi::TextureHandle depth) override;
		/// Vulkan has y down: the rectangle is given upside down (ADR-0007).
		void setViewport(const rhi::Viewport& viewport) override;
		void setScissor(const rhi::Rect& rect) override;
		void setPipeline(rhi::PipelineHandle pipeline) override;
		/// The size of a vertex must be the vertexStride of the pipeline: Vulkan has it there, and not in the buffer as D3D12.
		void setVertexBuffer(rhi::BufferHandle buffer) override;
		void setIndexBuffer(rhi::BufferHandle buffer) override;
		void setInstanceBuffer(rhi::BufferHandle buffer) override;
		/// Copies them at once. The next draw tells the shaders where they are, with a descriptor set.
		void setConstants(std::uint32_t slot, const void* data, std::uint32_t size) override;
		/// Nothing is drawn, after an error in the log, if there are not enough vertices in the buffer: the card would read
		/// anything after its end.
		void draw(std::uint32_t vertexCount, std::uint32_t firstVertex) override;
		/// The numbers that the indices give are not checked: only the GPU has them.
		void drawIndexed(std::uint32_t indexCount, std::uint32_t firstIndex, std::int32_t baseVertex, std::uint32_t instanceCount, std::uint32_t firstInstance) override;
		void drawIndexedIndirect(rhi::BufferHandle arguments, std::uint32_t offset, std::uint32_t maxDraws, rhi::BufferHandle count, std::uint32_t countOffset) override;

		// What the shaders read and write, for the draws and the dispatches. Only noted: the next of them gives it to its shaders.
		void setTexture(std::uint32_t slot, rhi::TextureHandle texture) override;
		void setBuffer(std::uint32_t slot, rhi::BufferHandle buffer) override;
		void setSampler(std::uint32_t slot, rhi::SamplerHandle sampler) override;
		void setStorageBuffer(std::uint32_t slot, rhi::BufferHandle buffer) override;
		void setStorageTexture(std::uint32_t slot, rhi::TextureHandle texture, std::uint32_t level) override;

		// Compute, on both queues. A dispatch cannot be inside a rendering: it ends the one that has begun.
		void setComputePipeline(rhi::ComputePipelineHandle pipeline) override;
		void dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) override;
		void dispatchIndirect(rhi::BufferHandle arguments, std::uint32_t offset) override;

		/// Vulkan has no state for a buffer: it is told what must have finished, and what must wait.
		void barrier(rhi::BufferHandle buffer, rhi::ResourceState before, rhi::ResourceState after) override;
		/// Through a buffer that both see, kept until the GPU is done with this recording.
		void updateBuffer(rhi::BufferHandle buffer, std::uint32_t offset, const void* data, std::uint32_t size) override;
		[[nodiscard]] rhi::ReadbackHandle readBuffer(rhi::BufferHandle buffer, std::uint32_t offset, std::uint32_t size) override;
		[[nodiscard]] rhi::ReadbackHandle readTexture(rhi::TextureHandle texture, std::uint32_t level) override;

		/// Changes the layout of a swap chain image, which says what it is ready for. The layouts we use: UNDEFINED (what
		/// it holds is lost), COLOR_ATTACHMENT_OPTIMAL (we draw into it) and PRESENT_SRC_KHR (it can be shown).
		/// As a barrier of D3D12, before must be its real layout, or UNDEFINED.
		void barrier(VkImage image, VkImageLayout before, VkImageLayout after);
		/// Fills an image with a color: x, y, z, w are red, green, blue, alpha, each from 0 to 1, in linear colours.
		/// The next draws can go on in it. The image must be in the layout COLOR_ATTACHMENT_OPTIMAL. size is that of the image, in pixels.
		void clear(VkImageView view, VkExtent2D size, const math::Vec4& color);

		/// The queue it must be sent to.
		[[nodiscard]] rhi::QueueType queue() const noexcept { return _queue; }
		/// What Vulkan asks for in its functions: the last recording. It stays the property of this object, and begin()
		/// changes it.
		[[nodiscard]] VkCommandBuffer handle() const noexcept { return _recordings[_slot].commands; }

		/// The copies for the program recorded since begin(): the device notes when they will be done.
		[[nodiscard]] const std::vector<rhi::ReadbackHandle>& readbacks() const noexcept { return _readbacks; }
		/// What it expects of the storage buffers. Debug builds only.
		[[nodiscard]] const rhi::ListBufferStates& bufferStates() const noexcept { return _bufferStates; }

	private:
		// Empty: create() fills it. The destructor also runs when create() stops halfway.
		CommandList() = default;

		struct Recording {
			VkCommandPool pool{ VK_NULL_HANDLE };			// the memory of the commands
			VkCommandBuffer commands{ VK_NULL_HANDLE };		// belongs to pool, and goes with it
			std::vector<Buffer> staging;					// the bytes of updateBuffer
			std::unique_ptr<DescriptorPools> descriptors;	// where its draws find their resources
		};

		/// False, after an error in the log, on the compute queue, which cannot draw. call is the method that asks.
		bool isGraphics(std::string_view call) const;
		/// Whether the pipeline and the target are there and suit each other. Logs an error if not.
		bool canDraw() const;
		/// Whether the instance buffer has what the pipeline reads. Logs an error if not.
		bool hasInstances(std::uint32_t instanceCount, std::uint32_t firstInstance) const;
		/// The same for the pipeline of the dispatches.
		bool canDispatch() const;

		// Where the bytes of setConstants are.
		struct Constants {
			VkBuffer page{ VK_NULL_HANDLE };	// null: not set
			std::uint32_t offset{ 0 };
			std::uint32_t size{ 0 };			// that setConstants was given
		};
		/// A level of a storage texture, which a shader writes.
		struct StorageTexture {
			rhi::TextureHandle texture;
			std::uint32_t level{ 0 };
			bool operator==(const StorageTexture&) const = default;
		};
		/// What is in the slots of the shaders. A t slot has a texture or a buffer, a u slot too: the other one is null.
		struct Resources {
			std::array<Constants, rhi::kMaxConstantBufferSlots> constants;
			std::array<rhi::TextureHandle, rhi::kMaxTextureSlots> textures;
			std::array<rhi::BufferHandle, rhi::kMaxTextureSlots> buffers;
			std::array<rhi::SamplerHandle, rhi::kMaxSamplerSlots> samplers;
			std::array<rhi::BufferHandle, rhi::kMaxStorageSlots> storageBuffers;
			std::array<StorageTexture, rhi::kMaxStorageSlots> storageTextures;
		};
		/// What the shaders of the draws, or those of the dispatches, see now. Vulkan keeps the two apart.
		struct Binding {
			VkPipelineBindPoint point{ VK_PIPELINE_BIND_POINT_GRAPHICS };
			VkDescriptorSet set{ VK_NULL_HANDLE };
			VkDescriptorSetLayout layout{ VK_NULL_HANDLE };	// of set
			Resources resources;							// only the slots that they read
		};
		/// Whether everything that the shaders use was set, and suits them. Logs an error if not.
		/// @param what What is skipped without it, for the log: "Draw" or "Dispatch".
		bool canUse(const rhi::ShaderUses& uses, std::string_view what) const;
		/// Gives their resources to the shaders of a pipeline: another descriptor set if one of them is elsewhere or if the
		/// pipeline changed, and only other offsets if the constants moved in their page. canUse() must have accepted them. False,
		/// after an error in the log, if Vulkan has no memory left.
		bool bindResources(Binding& binding, const rhi::ShaderUses& uses, const PipelineLayout& layout);
		/// Another descriptor set, with what these shaders use. False as above.
		bool writeSet(Binding& binding, const rhi::ShaderUses& uses, const PipelineLayout& layout);
		/// The storage buffers that the shaders use must be ready for it. Debug builds only.
		void checkStates(const rhi::ShaderUses& uses, bool isCompute);
		/// The last thing before a draw: the shaders have their resources, we are in a rendering, and the instances are ready
		/// to be read. False if there is nothing to do but to skip the draw.
		bool prepareDraw();
		/// The same before a dispatch, which cannot be in a rendering.
		bool prepareDispatch();
		/// Where the draws go. A view that is null: nothing is drawn there. Both are null: there is no target.
		struct Targets {
			VkImageView color{ VK_NULL_HANDLE };
			VkImageView depth{ VK_NULL_HANDLE };
			VkExtent2D size{};		// of the area drawn, in pixels: inside both images
			bool operator==(const Targets& other) const noexcept
			{
				return color == other.color && depth == other.depth && size.width == other.size.width && size.height == other.size.height;
			}
		};
		/// What follows draws into targets. The images keep what they hold, or are filled: with *color if it is not null, and with
		/// the farthest depth if clearsDepth.
		void beginRendering(const Targets& targets, const math::Vec4* color, bool clearsDepth);
		/// Before what cannot be inside a rendering. Does nothing if there is none.
		void endRendering();

		/// The storage buffer of a copy. nullptr, after an error in the log, if there is something wrong.
		const Buffer* storageBuffer(rhi::BufferHandle handle, std::uint32_t offset, std::uint64_t size, std::string_view verb) const;
		/// The same for the numbers of an indirect draw or dispatch.
		const Buffer* argumentBuffer(rhi::BufferHandle handle, std::uint32_t offset, std::uint64_t size, std::string_view verb) const;
		/// A command that needs the buffer in this state is about to be recorded. Debug builds only.
		void checkState(rhi::BufferHandle handle, rhi::StateSet accepted);
		void destroyStaging(Recording& recording);

		Functions _functions;
		VkDevice _device{ VK_NULL_HANDLE };		// not ours: the pools are destroyed with it
		// One is written while the GPU reads the other.
		std::array<Recording, rhi::kFramesInFlight> _recordings;
		std::uint32_t _slot{ 0 };				// the last one written
		rhi::QueueType _queue{ rhi::QueueType::Graphics };
		Device* _owner{ nullptr };

		// What is set for the next draws. begin() forgets it.
		Targets _target;
		rhi::Format _targetFormat{ rhi::Format::Unknown };
		rhi::Format _depthFormat{ rhi::Format::Unknown };	// Unknown: no depth target
		std::optional<Pipeline> _pipeline;
		std::optional<ComputePipeline> _computePipeline;
		// What the buffers hold: a stride of 0 when none is set.
		struct Elements {
			std::uint32_t stride{ 0 };	// bytes of one of them
			std::uint32_t count{ 0 };
		};
		Elements _vertices;
		Elements _indices;
		Elements _instances;
		Resources _resources;				// what was set, for the draws and the dispatches
		Binding _draws;
		Binding _dispatches;
		rhi::BufferHandle _instanceStorage;	// the instance buffer, if it is a storage buffer: it has a state
		Targets _rendering;					// where the rendering that has begun draws; null: none has

		std::vector<rhi::ReadbackHandle> _readbacks;
		rhi::ListBufferStates _bufferStates;
	};
}
