#pragma once

/// @file
/// CommandList: the commands the CPU records for the GPU, then submits in one go (ADR-0016,
/// section 1).

#include <cstdint>
#include <type_traits>

#include "Math/Vector.h"
#include "RHI/Handle.h"

namespace lattice::rhi {
	/// What a resource is being used for. A barrier moves it from one state to another; the GPU
	/// finishes the old use before starting the new one (ADR-0016, section 1).
	enum class ResourceState : std::uint8_t {
		Present = 0,		///< shown on screen, or ready to be: a back buffer outside the frame
		RenderTarget = 1,	///< drawn into
		DepthWrite = 2,		///< a depth target being drawn with; it is created in this state, and leaves it only to be read by the shaders (ADR-0022)
		CopySource = 3,		///< being copied from, by readTexture or readBuffer
		CopyDest = 4,		///< being copied to, by updateBuffer (ADR-0027, section 1)
		ShaderRead = 5,		///< read by the shaders of any stage: a TextureUsage::RenderTarget once drawn (ADR-0021), or a storage buffer, as an instance buffer too
		ComputeRead = 6,	///< read by compute shaders only: the reading state of the compute queue, which knows nothing of the pixel shaders (ADR-0027, section 1)
		ShaderWrite = 7,	///< read and written by compute shaders, through a u register (ADR-0022, section 5)
		IndirectArgument = 8		///< a storage buffer an indirect draw or dispatch reads its numbers from (ADR-0022, section 6)
	};

	/// How clip space maps to the pixels of the render target: x, y in [-1, 1] become the
	/// rectangle (x, y, width, height), in pixels from the top-left corner; depth in [0, 1] becomes
	/// [minDepth, maxDepth]. (0, 0, width, height) fills the whole target.
	struct Viewport {
		float x{0.0f};
		float y{0.0f};
		float width{0.0f};
		float height{0.0f};
		float minDepth{0.0f};
		float maxDepth{1.0f};
	};

	/// The most groups a dispatch may run in each direction: the limit of D3D12, which every GPU that runs
	/// Vulkan or OpenGL compute shaders reaches too.
	inline constexpr std::uint32_t kMaxDispatchGroups = 65535;

	/// The numbers of a CommandList::dispatchIndirect, as they are in the buffer. The same bytes for every
	/// backend, and for an HLSL struct with the same members.
	struct DispatchArguments {
		std::uint32_t x{ 0 };	///< groups in each direction, at most kMaxDispatchGroups: nothing checks it
		std::uint32_t y{ 1 };
		std::uint32_t z{ 1 };
	};
	static_assert(sizeof(DispatchArguments) == 12);

	/// The numbers of one draw of a CommandList::drawIndexedIndirect, as they are in the buffer: the
	/// parameters of drawIndexed, in another order. The same bytes for every backend, and for an HLSL
	/// struct with the same members.
	struct DrawIndexedArguments {
		std::uint32_t indexCount{ 0 };
		std::uint32_t instanceCount{ 1 };	///< 0: nothing is drawn
		std::uint32_t firstIndex{ 0 };
		std::int32_t baseVertex{ 0 };
		std::uint32_t firstInstance{ 0 };
	};
	static_assert(sizeof(DrawIndexedArguments) == 20);

	/// A rectangle of pixels, from the top-left corner.
	struct Rect {
		std::int32_t x{0};
		std::int32_t y{0};
		std::uint32_t width{0};
		std::uint32_t height{0};
	};

	/// Commands recorded by the CPU between begin() and end(), then submitted to the GPU by the
	/// device. Each backend derives from it; the engine only holds a CommandList.
	///
	/// It owns backend objects (the D3D12 command list and allocators), so it cannot be copied.
	/// Only a backend can construct one.
	class CommandList {
	public:
		/// Releases the backend's objects. Virtual: a backend's command list is destroyed through
		/// a CommandList.
		virtual ~CommandList() = default;

		CommandList(const CommandList&) = delete;
		CommandList& operator=(const CommandList&) = delete;

		/// Starts recording, once per frame. Forgets the commands of the last recording.
		virtual void begin() = 0;
		/// Stops recording. The list can then be submitted to the device.
		virtual void end() = 0;

		/// Records that texture moves from state before to state after. From ShaderWrite to ShaderWrite, the
		/// next dispatch waits for what the previous one wrote.
		///
		/// A list of the compute queue only accepts ComputeRead, ShaderWrite, IndirectArgument, CopySource and
		/// CopyDest: with another state, the barrier is ignored after an error in the log. A list of the
		/// graphics queue puts the texture in one of them first, and takes it back from there after (ADR-0027,
		/// section 2).
		virtual void barrier(TextureHandle texture, ResourceState before, ResourceState after) = 0;
		/// The same for a buffer created with BufferUsage::Storage. It is created in the ShaderRead state, and
		/// keeps its state from one command list to the next, as a texture does: each change of use needs a
		/// barrier, the first one of a list too (ADR-0027, section 1). From ShaderWrite to ShaderWrite, the
		/// next dispatch waits for what the previous one wrote; from CopyDest to CopyDest, the next
		/// updateBuffer for the previous one. In Debug builds, a missing or wrong barrier is an error in the
		/// log, at the latest when the list is submitted (BufferStates).
		virtual void barrier(BufferHandle buffer, ResourceState before, ResourceState after) = 0;
		/// Records the clearing of target to color: x, y, z, w are red, green, blue, alpha, each
		/// from 0 to 1. target must be in the RenderTarget state.
		virtual void clearRenderTarget(TextureHandle target, const math::Vec4& color) = 0;
		/// Records the clearing of texture, a depth target, to the farthest depth: nothing hides the
		/// next draws. There is no value to give: with reversed-Z the farthest is 0 (ADR-0019,
		/// section 3). texture must be in the DepthWrite state.
		virtual void clearDepth(TextureHandle texture) = 0;

		// Drawing: set the target, the viewport, the scissor, the pipeline and the vertices, then
		// draw. They stay set for the following draws, until begin() forgets them.

		/// The following draws draw into target, which must be in the RenderTarget state, and use
		/// depth to hide what is behind. A null depth: no depth target. The pipeline must agree:
		/// its renderTargetFormat is the one of target, and its depthFormat the one of depth, or Unknown
		/// without it (ADR-0019, section 5).
		/// A null target with a depth: only the depth is written, with a pipeline whose renderTargetFormat
		/// is Unknown (ADR-0023, section 8). Both null is an error.
		virtual void setRenderTarget(TextureHandle target, TextureHandle depth = {}) = 0;
		/// The following draws map clip space to viewport.
		virtual void setViewport(const Viewport& viewport) = 0;
		/// The following draws only write the pixels inside rect. There is no default: without
		/// it, nothing is drawn.
		virtual void setScissor(const Rect& rect) = 0;
		/// The following draws use pipeline: its shaders, vertex layout, fixed states, topology.
		virtual void setPipeline(PipelineHandle pipeline) = 0;
		/// The following draws read their vertices from buffer, created with BufferUsage::Vertex.
		virtual void setVertexBuffer(BufferHandle buffer) = 0;
		/// The following drawIndexed read their indices from buffer, created with BufferUsage::Index
		/// (ADR-0019, section 1).
		virtual void setIndexBuffer(BufferHandle buffer) = 0;
		/// The following draws read the perInstance attributes of their pipeline from buffer, one element per
		/// instance. Its stride must be the instanceStride of the pipeline. Created with
		/// BufferUsage::Vertex, or with BufferUsage::Storage: a compute shader can then write the list of
		/// what to draw, before a barrier to ShaderRead (ADR-0022, section 6).
		virtual void setInstanceBuffer(BufferHandle buffer) = 0;
		/// Copies size bytes from data at once, and binds them to constant buffer slot slot (the
		/// HLSL cbuffer at register(b<slot>)) for the following draws and dispatches (ADR-0018, section
		/// 2). data can be reused right after the call. The binding stays across setPipeline. Slots go from
		/// 0 to kMaxConstantBufferSlots - 1; a constant buffer is at most 64 KiB.
		virtual void setConstants(std::uint32_t slot, const void* data, std::uint32_t size) = 0;
		/// setConstants(slot, &value, sizeof(T)): value's layout must match the HLSL cbuffer,
		/// which packs its members into 16-byte vectors.
		template<typename T>
		void setConstants(std::uint32_t slot, const T& value)
		{
			static_assert(std::is_trivially_copyable_v<T>, "constants are copied as bytes");
			setConstants(slot, &value, static_cast<std::uint32_t>(sizeof(T)));
		}
		/// The following draws and dispatches read texture at texture slot slot (the HLSL Texture2D at
		/// register(t<slot>), or TextureCube for a cube). Created with TextureUsage::Sampled, it needs no barrier; with
		/// any other usage, it must be in the ShaderRead state. The binding stays across
		/// setPipeline. A depth target gives its depth in the red channel: from 0, the farthest, to 1
		/// (ADR-0019, section 4). Slots go from 0 to kMaxTextureSlots - 1 (ADR-0020, section 3).
		virtual void setTexture(std::uint32_t slot, TextureHandle texture) = 0;
		/// The following draws and dispatches read buffer, created with BufferUsage::Storage, at slot slot
		/// (the HLSL StructuredBuffer at register(t<slot>)). The textures share these slots: a buffer
		/// takes the place of the texture that was there. Its stride must be the size of the struct in
		/// the shader. The binding stays across setPipeline (ADR-0022, section 2).
		virtual void setBuffer(std::uint32_t slot, BufferHandle buffer) = 0;
		/// The following dispatches read and write buffer, created with BufferUsage::Storage, at storage
		/// slot slot (the HLSL RWStructuredBuffer at register(u<slot>)). Slots go from 0 to
		/// kMaxStorageSlots - 1. The rest is as for setBuffer. Before anything else uses what a dispatch
		/// wrote, even another dispatch, put a barrier from ShaderWrite.
		virtual void setStorageBuffer(std::uint32_t slot, BufferHandle buffer) = 0;
		/// The following draws and dispatches read their textures through sampler at sampler slot slot (the HLSL
		/// SamplerState at register(s<slot>)). The binding stays across setPipeline. Slots go from 0
		/// to kMaxSamplerSlots - 1. The shader picks which sampler reads which texture.
		virtual void setSampler(std::uint32_t slot, SamplerHandle sampler) = 0;
		/// Draws vertexCount vertices of the vertex buffer, from firstVertex: 3 for one triangle. A
		/// pipeline without vertexAttributes needs no vertex buffer: its shader makes the vertices from
		/// SV_VertexID, for a triangle that covers the screen (ADR-0021, section 9). firstVertex must then be 0,
		/// or nothing is drawn, after an error in the log: the APIs do not agree on where SV_VertexID starts
		/// (ADR-0027, section 4).
		/// The default argument is here only: an override that repeated it could give another one.
		virtual void draw(std::uint32_t vertexCount, std::uint32_t firstVertex = 0) = 0;
		/// Draws the vertices named by indexCount indices of the index buffer, from firstIndex: 36 for
		/// a cube. A vertex used by several triangles is stored once. The indices read must all be
		/// inside the buffer, or nothing is drawn (ADR-0019, section 1).
		/// @param indexCount How many indices to read.
		/// @param firstIndex Where to start in the index buffer, in indices.
		/// @param baseVertex Added to each index read: several meshes can share one vertex buffer.
		/// @param instanceCount How many times to draw it all; 0 draws nothing.
		/// @param firstInstance The element of the instance buffer the first instance reads. The shader must
		/// not use SV_InstanceID: it counts from 0 in D3D12, and from firstInstance in Vulkan.
		virtual void drawIndexed(std::uint32_t indexCount, std::uint32_t firstIndex = 0, std::int32_t baseVertex = 0,
			std::uint32_t instanceCount = 1, std::uint32_t firstInstance = 0) = 0;
		/// Several drawIndexed, whose parameters are DrawIndexedArguments one after the other in a buffer: a
		/// compute shader can write them, and so decide what is drawn (ADR-0022, section 6). The checks of
		/// drawIndexed on the numbers cannot be made: the CPU does not know them. The buffers, created
		/// with BufferUsage::Storage, must be in the IndirectArgument state.
		/// @param arguments The buffer of the DrawIndexedArguments.
		/// @param offset Where the first one is, in bytes: a multiple of 4.
		/// @param maxDraws How many there are at most: they must all be inside the buffer.
		/// @param count A buffer that holds how many to draw, as a uint32: maxDraws of them if it is more.
		/// A null handle draws maxDraws of them.
		/// @param countOffset Where that number is, in bytes: a multiple of 4.
		virtual void drawIndexedIndirect(BufferHandle arguments, std::uint32_t offset, std::uint32_t maxDraws,
			BufferHandle count = {}, std::uint32_t countOffset = 0) = 0;
		/// The following dispatches write a level of texture, created with TextureUsage::Storage, at storage
		/// slot slot (the HLSL RWTexture2D at register(u<slot>), or RWTexture2DArray for the six
		/// faces of a cube). It must be in the ShaderWrite state. The
		/// storage buffers share these slots. The type in the HLSL must match the format: float4 for
		/// RGBA8Unorm and RGBA16Float, float for R32Float, uint for R32Uint. The shader can read the last
		/// two where it writes them, not the others (ADR-0022, section 3).
		/// @param level Which mipmap to write; 0 is the full image.
		virtual void setStorageTexture(std::uint32_t slot, TextureHandle texture, std::uint32_t level = 0) = 0;

		// Compute: set the compute pipeline and what it reads and writes, then dispatch. The slots
		// are the ones of the draws: a cbuffer or a texture set for one is there for the other
		// (ADR-0022, section 4).

		/// The following dispatches run the shader of pipeline. The pipeline of the draws does not change.
		virtual void setComputePipeline(ComputePipelineHandle pipeline) = 0;
		/// Runs x * y * z groups of threads; the numthreads of the shader says how many threads a group
		/// has. For 1000 numbers and numthreads(64, 1, 1), x is 16: rounded up. 0 runs nothing; the
		/// most is kMaxDispatchGroups for each. If the shader uses a slot that nothing set, it logs an
		/// error and runs nothing.
		virtual void dispatch(std::uint32_t x, std::uint32_t y = 1, std::uint32_t z = 1) = 0;
		/// A dispatch whose numbers of groups are a DispatchArguments in a buffer: a compute shader can
		/// write how much work the next one has (ADR-0022, section 6). The buffer, created with
		/// BufferUsage::Storage, must be in the IndirectArgument state.
		/// @param offset Where the DispatchArguments is, in bytes: a multiple of 4.
		virtual void dispatchIndirect(BufferHandle arguments, std::uint32_t offset = 0) = 0;

		/// Records a copy of texture for the CPU, which gets it with Device::takeReadback once the
		/// GPU has made it (ADR-0020, section 5). The pixels are those left by the commands recorded
		/// before. The format of texture must be one of those with 4 x 8 bits, RGBA16Float, RG16Float,
		/// R32Float or R32Uint. A back buffer, a render target or a storage texture must be in the CopySource state; a
		/// sampled texture needs no barrier.
		/// @param level Which of its mipmaps to copy; 0 is the full image. Of a cube, only the face +X is copied.
		/// @return A null handle if it fails; the reason is in the log.
		[[nodiscard]] virtual ReadbackHandle readTexture(TextureHandle texture, std::uint32_t level = 0) = 0;

		/// Writes a part of buffer, created with BufferUsage::Storage. data is copied at once, and can be
		/// reused right after the call; the commands recorded after see the new bytes. buffer must be in
		/// the CopyDest state, and stays in it. Two updates of the same bytes need a barrier between them, from
		/// CopyDest to CopyDest (ADR-0027, section 1).
		/// @param offset Where to write in the buffer, in bytes.
		/// @param size How many bytes; offset + size must be inside the buffer, or nothing is written.
		virtual void updateBuffer(BufferHandle buffer, std::uint32_t offset, const void* data, std::uint32_t size) = 0;
		/// Records a copy of a part of buffer for the CPU, which gets it with Device::takeReadback, like
		/// readTexture. buffer, created with BufferUsage::Storage, must be in the CopySource state (ADR-0022,
		/// section 2).
		/// @param offset Where to read in the buffer, in bytes.
		/// @param size How many bytes; offset + size must be inside the buffer.
		/// @return A null handle if it fails; the reason is in the log.
		[[nodiscard]] virtual ReadbackHandle readBuffer(BufferHandle buffer, std::uint32_t offset, std::uint32_t size) = 0;
	protected:
		/// Only backends construct a command list.
		CommandList() = default;
	};
}
