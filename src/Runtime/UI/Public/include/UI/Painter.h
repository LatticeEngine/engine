#pragma once

/// @file
/// Painter: sends a DrawList to the GPU (ADR-0029, section 7).

#include <array>
#include <cstdint>

#include "RHI/Device.h"
#include "RHI/Format.h"
#include "RHI/Handle.h"

namespace lattice::rhi {
	class CommandList;
}

namespace lattice::ui {
	class DrawList;
	class GlyphAtlas;

	/// Draws the rectangles, the letters and the images of a DrawList over an image: one draw for each of its commands.
	///
	/// The triangles change every frame: it keeps one pair of buffers for each frame in flight, so that it never writes in the
	/// ones that the GPU is reading. The image of the letters rarely changes: it is made again when it does.
	class Painter {
	public:
		/// Creates nothing yet: the first draw() that has something to show does.
		/// @param device must outlive it.
		/// @param targetFormat of the images it draws over: SwapChain::format() for the back buffer.
		Painter(rhi::Device& device, rhi::Format targetFormat) noexcept;
		/// Destroys the pipelines, the buffers and the image, once the GPU is done with them.
		~Painter();

		Painter(const Painter&) = delete;
		Painter& operator=(const Painter&) = delete;

		/// Records the draws of list over target, without a depth buffer. Changes the target, the viewport, the scissor, the pipeline,
		/// the constants, the texture and the sampler of slot 0. An empty list records nothing.
		///
		/// If the shaders are missing, nothing is drawn, and the log says it once.
		/// @param commandList open, between Device::beginFrame and Device::endFrame.
		/// @param target in the RenderTarget state.
		/// @param width, height of target, in pixels.
		/// @param atlas the one that the texts of list were made with. Always the same one: only its version tells that it has changed.
		/// @pre At most once per frame: a second one would write over the triangles of the first.
		void draw(rhi::CommandList& commandList, rhi::TextureHandle target, std::uint32_t width, std::uint32_t height, const DrawList& list,
			const GlyphAtlas& atlas);

	private:
		/// The triangles of one frame. The capacities are in elements, not in bytes.
		struct Buffers {
			rhi::BufferHandle vertices;
			rhi::BufferHandle indices;
			std::uint32_t vertexCapacity{ 0 };
			std::uint32_t indexCapacity{ 0 };
		};

		// Creates the pipelines and the sampler, once. false if it failed, which is logged the first time.
		bool createPipelines();
		// Sends the image of atlas to the GPU, if it has changed since the last time. false if it failed: logged.
		bool sendImage(const GlyphAtlas& atlas);
		// Copies the triangles of list into buffers. If they are too small, larger ones take their place. false if it failed: logged.
		bool fill(Buffers& buffers, const DrawList& list);
		// A buffer of the GPU for at least count elements, in place of the old one, and its capacity. false if it failed: logged.
		bool grow(rhi::BufferHandle& buffer, std::uint32_t& capacity, std::uint32_t count, rhi::BufferUsage usage, std::uint32_t stride);

		rhi::Device& _device;
		rhi::Format _targetFormat;
		rhi::PipelineHandle _pipeline;		// of the rectangles and the letters
		rhi::PipelineHandle _imagePipeline;	// of DrawList::addImage
		rhi::SamplerHandle _sampler;		// the same; belongs to the device
		rhi::TextureHandle _image;			// the coverage of the atlas: one channel
		std::uint64_t _imageVersion{ 0 };	// GlyphAtlas::version when it was sent; 0: never
		bool _failed{ false };	// they cannot be created: not tried again
		std::array<Buffers, rhi::kFramesInFlight> _buffers;	// the one of a frame: currentFrame() % kFramesInFlight
	};
}
