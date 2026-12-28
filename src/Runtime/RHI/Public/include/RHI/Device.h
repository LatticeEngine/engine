#pragma once

/// @file
/// Device: the GPU the engine draws with, behind one interface for every backend (ADR-0016).

#include <cstdint>
#include <initializer_list>
#include <string_view>
#include <memory>
#include <optional>

#include "RHI/Backend.h"
#include "RHI/Buffer.h"
#include "RHI/Pipeline.h"
#include "RHI/CommandList.h"
#include "RHI/Handle.h"
#include "RHI/Readback.h"
#include "RHI/Sampler.h"
#include "RHI/Texture.h"

namespace lattice::platform {
	class Window;
}

namespace lattice::rhi {
	/// How many frames the CPU may record ahead of the GPU: it records frame N + 1 while the GPU
	/// runs frame N (ADR-0016, section 3). Everything that changes every frame exists this many
	/// times.
	inline constexpr std::uint32_t kFramesInFlight = 2;

	/// A queue of the GPU: lists of the same queue run one after the other, in the order of submit()
	/// (ADR-0022, section 7).
	enum class QueueType : std::uint8_t {
		Graphics = 0,	///< accepts everything
		Compute = 1		///< dispatches, copies and barriers, while the other one draws
	};

	/// The end of a command list on the GPU, given by Device::submit().
	struct SyncPoint {
		QueueType queue{ QueueType::Graphics };	///< the queue the list was sent to
		std::uint64_t value{ 0 };				///< its number on this queue, from 1; 0: nothing to wait for
	};

	class SwapChain;

	/// The GPU, as the engine sees it. Each backend derives from it (D3D12Device first) and the
	/// engine only ever holds a Device, created by createDevice() (ADR-0016, sections 4 and 5).
	///
	/// The device owns the GPU objects, so it cannot be copied. Only a backend can construct one.
	class Device {
	public:
		/// Releases the backend's objects. Virtual: a backend's device is destroyed through a Device.
		virtual ~Device() = default;

		Device(const Device&) = delete;
		void operator=(const Device&) = delete;


		/// The backend this device runs on.
		[[nodiscard]] virtual Backend backend() const noexcept  = 0;
		/// The name of the GPU the device was created on, as the driver gives it. The view stays
		/// valid as long as the device lives.
		[[nodiscard]] virtual std::string_view adapterName()  const noexcept = 0;

		/// Creates the swap chain of window, the images it shows (ADR-0016, step 3). nullptr if it
		/// fails; the reason is in the log. A file that destroys the result includes RHI/SwapChain.h.
		[[nodiscard]] virtual std::unique_ptr<SwapChain> createSwapChain(platform::Window& window) = 0;

		/// Blocks until the GPU has finished all the work sent to both queues. Call it before destroying or
		/// resizing a swap chain: its images may still be in use by a pending present (ADR-0016,
		/// section 6).
		virtual void waitIdle() = 0;

		/// The number of the frame being prepared: endFrame() and waitIdle() go to the next one. To use again a
		/// part of a resource, keep this number when it stops being used: the GPU no longer reads it once
		/// completedFrame() has reached it.
		[[nodiscard]] virtual std::uint64_t currentFrame() const = 0;
		/// The last frame the GPU has finished, on both queues; 0 before the first one.
		[[nodiscard]] virtual std::uint64_t completedFrame() const = 0;

		/// Creates a command list, closed. nullptr if it fails; the reason is in the log.
		/// @param queue Where submit() will send it. A QueueType::Compute list accepts dispatches, copies
		/// and barriers between the states that are not for drawing; anything else is logged and ignored.
		[[nodiscard]] virtual std::unique_ptr<CommandList> createCommandList(QueueType queue) = 0;
		/// The same for the graphics queue.
		[[nodiscard]] std::unique_ptr<CommandList> createCommandList() { return createCommandList(QueueType::Graphics); }

		/// Creates a buffer and copies desc.initialData into it, if any. A null handle if it fails;
		/// the reason is in the log.
		[[nodiscard]] virtual BufferHandle createBuffer(const BufferDesc& desc) = 0;
		/// Writes a part of a buffer created with BufferUsage::Vertex or Index, at any time: no command list
		/// is needed. data is copied at once, and can be reused right after the call. The GPU makes the copy before the
		/// next list submitted: even one that is already recorded sees the new bytes.
		///
		/// No frame in flight may still read this part: see currentFrame(). A storage buffer is written with
		/// CommandList::updateBuffer.
		/// @param offset Where to write in the buffer, in bytes.
		/// @param size How many bytes; 0 does nothing.
		/// @return false if it fails; the reason is in the log, and nothing is written.
		[[nodiscard]] virtual bool writeBuffer(BufferHandle buffer, std::uint64_t offset, const void* data, std::uint64_t size) = 0;
		/// Destroys a buffer. The GPU may still read it in a frame in flight: it is released once
		/// that frame is done (ADR-0016, section 3). A null handle is ignored.
		virtual void destroy(BufferHandle buffer) = 0;

		/// Creates a pipeline: its shaders, vertex layout and fixed states, compiled once by the
		/// driver (ADR-0016, section 1). A null handle if it fails; the reason is in the log.
		[[nodiscard]] virtual PipelineHandle createPipeline(const PipelineDesc& desc) = 0;
		/// Destroys a pipeline, once the GPU is done with the frames that may use it, as for
		/// buffers. A null handle is ignored.
		virtual void destroy(PipelineHandle pipeline) = 0;

		/// Creates a compute pipeline: a compute shader, compiled once by the driver (ADR-0022,
		/// section 1). A null handle if it fails; the reason is in the log.
		[[nodiscard]] virtual ComputePipelineHandle createComputePipeline(const ComputePipelineDesc& desc) = 0;
		/// Destroys a compute pipeline, once the GPU is done with the frames that may use it, as for
		/// buffers. A null handle is ignored.
		virtual void destroy(ComputePipelineHandle pipeline) = 0;

		/// Creates a texture: a depth target (ADR-0019, section 2), or an image the shaders read, with
		/// a copy of desc.levels (ADR-0020, section 2). A null handle if it fails; the reason is in
		/// the log.
		[[nodiscard]] virtual TextureHandle createTexture(const TextureDesc& desc) = 0;
		/// Destroys a texture, once the GPU is done with the frames that may use it, as for
		/// buffers. A null handle is ignored. The images of a swap chain belong to it: refused, with
		/// an error in the log.
		virtual void destroy(TextureHandle texture) = 0;

		/// The sampler of desc, created the first time it is asked for: the same description gives the
		/// same handle. A game uses a handful of them, so the device keeps them until it is destroyed:
		/// there is nothing to destroy (ADR-0020, section 3). A null handle if desc is not valid; the
		/// reason is in the log.
		[[nodiscard]] virtual SamplerHandle createSampler(const SamplerDesc& desc) = 0;
		/// What sampler was created from: to create another one that differs a little. nullptr if the handle
		/// is null. Valid until the next createSampler.
		[[nodiscard]] virtual const SamplerDesc* samplerDesc(SamplerHandle sampler) const = 0;

		/// The pixels asked for with CommandList::readTexture, or the bytes with readBuffer, once the GPU has copied them; nothing
		/// before that. It never blocks: ask again at the next frame, or call waitIdle() first. Giving
		/// the pixels releases readback, whose handle is no longer valid (ADR-0020, section 5).
		[[nodiscard]] virtual std::optional<ReadbackData> takeReadback(ReadbackHandle readback) = 0;
		/// Gives up a copy that is no longer wanted. A null handle, or one already taken, is ignored.
		virtual void destroy(ReadbackHandle readback) = 0;

		// A frame: beginFrame(), record (CommandList::begin ... end), submit(), present, endFrame().

		/// Starts a frame: waits until the GPU has finished the frame that used the same slot,
		/// kFramesInFlight frames ago, so that its per-frame objects can be reused.
		virtual void beginFrame() = 0;
		/// Sends a closed command list to the GPU, on the queue it was created for. It runs after the
		/// lists submitted before it on this queue. Nothing orders it with the ones of the other queue, but
		/// after (ADR-0022, section 7).
		///
		/// A texture or a storage buffer goes from one queue to the other in a state both know: ComputeRead,
		/// ShaderWrite, IndirectArgument, CopySource or CopyDest. The graphics list makes the barriers to and
		/// from the other states. Both queues can also read it in ShaderRead, without any barrier (ADR-0027,
		/// section 2).
		/// @param after The lists that must be done before this one starts. The GPU waits, not the CPU.
		/// @return Where the list ends. It can be ignored.
		virtual SyncPoint submit(CommandList& list, std::initializer_list<SyncPoint> after) = 0;
		/// The same, waiting for nothing.
		SyncPoint submit(CommandList& list) { return submit(list, {}); }
		/// Ends the frame: marks on both queues where it ends, then moves to the next slot. It is over
		/// when both have reached this place.
		virtual void endFrame() = 0;
	protected:
		/// Only backends construct a device.
		Device() = default;
	};
}