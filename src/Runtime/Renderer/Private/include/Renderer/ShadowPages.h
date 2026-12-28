#pragma once

/// @file
/// ShadowPages: finds the pages of the shadow maps that an image needs, and gives them a place in the pool, on
/// the GPU (ADR-0024, sections 4 and 7).

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "RHI/Handle.h"
#include "Renderer/ShadowMaps.h"

namespace lattice::rhi {
	class CommandList;
	class Device;
}

namespace lattice::renderer {
	/// What ShadowPages::update needs to know of the image.
	struct ShadowView {
		rhi::TextureHandle depth;			///< of the scene, in the ShaderRead state
		std::uint32_t width{ 0 };			///< of depth, in pixels
		std::uint32_t height{ 0 };
		math::Mat4 viewProjection;			///< the one depth was drawn with
		float pixelSize{ 0.0f };			///< the size of a pixel, in metres, 1 metre in front of the camera
		math::Vec3 eye{ 0.0f, 0.0f, 0.0f };
		float distance{ 0.0f };				///< from eye: no page of a clipmap is asked for beyond
		std::uint32_t poolSize{ 0 };		///< the side of the pool, in texels
		std::span<const Clipmap> clipmaps;	///< one per directional light, at most Light::kMaxDirectional, with as many levels each
		std::span<const ShadowLightConstants> lights;	///< the points and the spots. Their firstMap counts from the first of localMaps
		std::span<const LocalShadowMap> localMaps;	///< at most kMaxLocalMaps. They come after those of the clipmaps
		std::span<const ShadowChange> changes;		///< since the last update(): the pages there are drawn again
		bool keepsPages{ false };					///< those of the last update() are still in the pool. Otherwise all are drawn again
	};

	/// How the pool was used by a frame.
	struct ShadowUsage {
		std::uint32_t pages{ 0 };	///< RenderStats::shadowPages
		std::uint32_t coarser{ 0 };	///< RenderStats::shadowCoarser
	};

	/// Owns the page table: for each page of each map, its place in the pool. There are two, used in turn: a page that is
	/// still the same takes its place from the one of the previous frame, wherever its map is now in the table.
	class ShadowPages {
	public:
		/// Creates the buffers and the pipelines, or nullptr; the reason is in the log. device must outlive it.
		[[nodiscard]] static std::unique_ptr<ShadowPages> create(rhi::Device& device);
		~ShadowPages();

		ShadowPages(const ShadowPages&) = delete;
		ShadowPages& operator=(const ShadowPages&) = delete;

		/// Fills the page table, which is then in the ShaderRead state: each pixel asks for the page whose texels
		/// have its size, and for the one of the coarsest level, in the maps of each light that reaches it; then each page asked for gets a place. A page
		/// that no pixel asks for keeps its place, until another one needs it. If the pool is too small, all the pages are
		/// up to kMaxShadowCoarser levels coarser, and if this is not enough, some have none.
		/// Changes the slots b0, t0 to t2 and u0 to u3, shared with the draws.
		void update(rhi::CommandList& commandList, const ShadowView& view);
		/// Copies the counters for usage(), once nothing reads them any more. All the buffers are then in the
		/// ShaderRead state, as before update(), which the same list can call again.
		void finish(rhi::CommandList& commandList);

		/// The ShadowMapConstants of the frame, in the ShaderRead state after update().
		[[nodiscard]] rhi::BufferHandle maps() const noexcept { return _maps; }
		/// How many there are.
		[[nodiscard]] std::uint32_t mapCount() const noexcept { return _mapCount; }
		/// uint32 elements: see kPageGiven.
		[[nodiscard]] rhi::BufferHandle table() const noexcept { return _tables[_current]; }
		/// The ShadowPlace of each place of the pool, row by row, in the ShaderRead state after update().
		[[nodiscard]] rhi::BufferHandle places() const noexcept { return _places; }
		/// kShadowCounters uint32, in the ShaderRead state after update().
		[[nodiscard]] rhi::BufferHandle counters() const noexcept { return _counters; }
		/// Of the last frame the CPU knows about, a few frames before. Call it once per frame.
		[[nodiscard]] ShadowUsage usage();
		/// The number of the last update(): the pages to draw have it as ShadowPlace::drawnFrame.
		[[nodiscard]] std::uint32_t frame() const noexcept { return _frame; }

	private:
		explicit ShadowPages(rhi::Device& device) : _device(device) {}
		// Links the maps of view, in _mapConstants, to those of the previous frame, in _previousMaps.
		void linkMaps(const ShadowView& view);
		// Gives _changes room for count elements. false on failure, which the device logged.
		bool reserveChanges(std::uint32_t count);

		rhi::Device& _device;
		rhi::BufferHandle _maps;		// ShadowMapConstants
		rhi::BufferHandle _lights;		// ShadowLightConstants
		std::array<rhi::BufferHandle, 2> _tables;	// kMaxShadowPages elements, then the frame that filled it
		std::uint32_t _current{ 0 };	// the one of the last update()
		rhi::BufferHandle _places;		// ShadowPlace, for the largest pool
		rhi::BufferHandle _available;	// the places to take, the first one first
		rhi::BufferHandle _counters;	// kShadowCounters elements
		rhi::BufferHandle _changes;		// ShadowChange; null until something changes
		std::uint32_t _changeCapacity{ 0 };
		std::uint32_t _frame{ 0 };
		std::vector<rhi::ReadbackHandle> _usages;	// the counters, on their way to the CPU, the oldest first
		ShadowUsage _usage;
		std::uint32_t _mapCount{ 0 };
		std::vector<ShadowMapConstants> _mapConstants;		// of the frame; kept to avoid an allocation, like the next one
		std::vector<ShadowLightConstants> _lightConstants;
		std::vector<Clipmap> _previousClipmaps;				// of the last update()
		std::vector<ShadowMapConstants> _previousMaps;
		rhi::ComputePipelineHandle _ask;
		rhi::ComputePipelineHandle _keep;
		rhi::ComputePipelineHandle _coarsen;
		rhi::ComputePipelineHandle _forget;
		rhi::ComputePipelineHandle _claim;
		rhi::ComputePipelineHandle _sort;
		rhi::ComputePipelineHandle _give;
	};
}
