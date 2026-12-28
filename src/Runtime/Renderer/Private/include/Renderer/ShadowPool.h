#pragma once

/// @file
/// ShadowPool: the texture that holds the pages of the shadow maps, and what draws the objects into them
/// (ADR-0024, section 4).

#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "RHI/Handle.h"
#include "Renderer/ShadowMaps.h"

namespace lattice::rhi {
	class CommandList;
	class Device;
	struct ShaderBytecode;
}

namespace lattice::renderer {
	class Material;
	class ShadowPages;
	struct FrameConstants;

	/// The objects whose meshes are in the same buffers, and that have the same holes: one indirect draw.
	struct ShadowBlock {
		rhi::BufferHandle vertices;
		rhi::BufferHandle indices;
		std::uint32_t objectCount{ 0 };
		const Material* mask{ nullptr };	///< their material if it is masked: one draw has one set of textures. nullptr for all the others
	};

	/// The pipeline that draws objects into the pool, or a null handle; the reason is in the log.
	/// @param vertex LatticeShadow, or LatticeShadowMask with a pixel shader.
	/// @param pixel The one of a masked surface; nullptr: only the depth, without holes.
	[[nodiscard]] rhi::PipelineHandle createShadowPipeline(rhi::Device& device, const rhi::ShaderBytecode& vertex, const rhi::ShaderBytecode* pixel, std::string_view name);

	/// Owns the pool: a depth texture made of pages of 128 x 128 texels. The GPU chooses which objects go into which
	/// pages, then draws them all.
	class ShadowPool {
	public:
		/// The most instances, an object in a page, of a frame. The others are not drawn, and an error is logged.
		static constexpr std::uint32_t kMaxInstances = 262'144;

		/// Creates the pipelines and the lists, not the texture: call resize(). nullptr on failure; the reason is in the
		/// log. device must outlive it.
		[[nodiscard]] static std::unique_ptr<ShadowPool> create(rhi::Device& device);
		~ShadowPool();

		ShadowPool(const ShadowPool&) = delete;
		ShadowPool& operator=(const ShadowPool&) = delete;

		/// Gives the pool this side, in texels: a power of 2. If the texture cannot be created, half of it is tried, with
		/// a warning, and so on down to 1024. Does nothing if side did not change.
		/// @return The side it has, or 0 if there is no texture at all.
		std::uint32_t resize(std::uint32_t side);

		/// Whether the pages drawn before are gone: the texture is new, or the CPU learns that some objects were not drawn
		/// in them. ShadowPages must then keep none. Call it once per frame, after resize().
		[[nodiscard]] bool hasLostPages();

		/// Draws objects into the pages that pages asks to draw, cleared before, after ShadowPages::update. The others do not
		/// change. The pool is then in the ShaderRead state. Changes the render target, the viewport, the scissor, the pipelines, and the slots b0
		/// to b2, t0 to t2, u0 to u2 and those of the materials.
		/// @param frame What a masked surface could read.
		/// @param objects firstDraw and maxDraws are filled here.
		/// @param blocks Those of the objects: ShadowObjectConstants::block is a place in it.
		void draw(rhi::CommandList& commandList, const ShadowPages& pages, const FrameConstants& frame, std::span<ShadowObjectConstants> objects, std::span<const ShadowBlock> blocks);
		/// Puts everything back as it was before draw(), which the same list can then call again.
		void finish(rhi::CommandList& commandList);

		/// A D32Float depth target, in the DepthWrite state outside of draw() and finish(). Null before resize().
		[[nodiscard]] rhi::TextureHandle texture() const noexcept { return _texture; }

	private:
		// A storage buffer that grows with what it holds.
		struct List {
			rhi::BufferHandle buffer;
			std::uint32_t capacity{ 0 };	// in elements
		};

		explicit ShadowPool(rhi::Device& device) : _device(device) {}
		// Gives list room for count elements; what it held is lost. false on failure, which the device logged.
		bool reserve(List& list, std::uint32_t count, std::uint32_t stride, const char* name);
		// Logs, once, that instances of a previous frame were not drawn.
		void checkLost();

		rhi::Device& _device;
		rhi::TextureHandle _texture;
		std::uint32_t _askedSide{ 0 };
		std::uint32_t _side{ 0 };			// the real one

		List _objects;						// ShadowObjectConstants
		List _counts;						// uint32: the instances, those that were lost, then the draws of each block
		std::vector<std::uint32_t> _zeros;	// what _counts starts with
		rhi::BufferHandle _instances;		// kMaxInstances ShadowInstance
		rhi::BufferHandle _arguments;		// kMaxInstances DrawIndexedArguments, shared between the blocks
		rhi::ComputePipelineHandle _choose;
		bool _isNew{ false };				// the texture has never been cleared
		rhi::PipelineHandle _clear;			// of the pages to draw
		rhi::PipelineHandle _pipeline;
		bool _hasDrawn{ false };			// draw() has used the lists

		std::vector<rhi::ReadbackHandle> _lost;	// the start of _counts, on its way to the CPU, the oldest first
		bool _lostLogged{ false };
		bool _isIncomplete{ false };		// objects are missing in some pages: they must be drawn again
	};
}
