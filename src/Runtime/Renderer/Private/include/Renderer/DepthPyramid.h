#pragma once

/// @file
/// DepthPyramid: the depth of the scene, smaller and smaller, for the screen reflections (ADR-0025, section 5).

#include <cstdint>
#include <memory>

#include "RHI/Handle.h"

namespace lattice::rhi {
	class CommandList;
	class Device;
}

namespace lattice::renderer {
	/// Owns an R32Float texture whose first level is the depth of the scene. Each pixel of the next ones keeps the closest
	/// depth of the pixels it covers, the largest since 1 is the closest: a ray that stays in front of it can go
	/// through all of them at once.
	///
	/// The pixel (x, y) of the scene is in (min(x >> n, width of the level n - 1), and the same for y): with an odd size,
	/// the last pixel covers three.
	class DepthPyramid {
	public:
		/// nullptr on failure; the reason is in the log. device must outlive it.
		[[nodiscard]] static std::unique_ptr<DepthPyramid> create(rhi::Device& device);
		~DepthPyramid();

		DepthPyramid(const DepthPyramid&) = delete;
		DepthPyramid& operator=(const DepthPyramid&) = delete;

		/// The size of the depths to come; does nothing if it is the same. false if the texture could not be created: the
		/// reason is logged once, and it is tried again at another size only.
		[[nodiscard]] bool resize(std::uint32_t width, std::uint32_t height);
		/// Fills every level. Changes the compute pipeline and the slots b0, t0, u0 and u1.
		/// @param depth In the ShaderRead state, with the size given to resize(), which returned true.
		void update(rhi::CommandList& commandList, rhi::TextureHandle depth);

		/// In the ShaderRead state outside of update(). Null until resize().
		[[nodiscard]] rhi::TextureHandle texture() const noexcept { return _texture; }
		/// Down to one pixel.
		[[nodiscard]] std::uint32_t levelCount() const noexcept { return _levelCount; }

	private:
		explicit DepthPyramid(rhi::Device& device) : _device(device) {}

		rhi::Device& _device;
		rhi::TextureHandle _texture;
		rhi::ComputePipelineHandle _copyPipeline;
		rhi::ComputePipelineHandle _reducePipeline;
		std::uint32_t _width = 0;
		std::uint32_t _height = 0;
		std::uint32_t _levelCount = 0;
	};
}
