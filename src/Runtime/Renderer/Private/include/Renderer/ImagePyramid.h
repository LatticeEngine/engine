#pragma once

/// @file
/// ImagePyramid: an image, smaller and more blurred at each level, for the screen reflections (ADR-0025, section 5).

#include <cstdint>
#include <memory>

#include "RHI/Handle.h"

namespace lattice::rhi {
	class CommandList;
	class Device;
}

namespace lattice::renderer {
	/// Owns an RGBA16Float texture whose first level is an image at half its size. Each next one is the one before, blurred
	/// and at half its size: a rough surface reads a smaller one. What is infinite or not a number in the image is
	/// removed: a reflection shows the image before, which has reflections too, and it would never leave.
	class ImagePyramid {
	public:
		/// At most: the smallest levels of a large image would mix everything.
		static constexpr std::uint32_t kMaxLevels = 7;

		/// nullptr on failure; the reason is in the log. device must outlive it.
		[[nodiscard]] static std::unique_ptr<ImagePyramid> create(rhi::Device& device);
		~ImagePyramid();

		ImagePyramid(const ImagePyramid&) = delete;
		ImagePyramid& operator=(const ImagePyramid&) = delete;

		/// The size of the images to come; does nothing if it is the same. false if a texture could not be created: the
		/// reason is logged once, and it is tried again at another size only.
		[[nodiscard]] bool resize(std::uint32_t width, std::uint32_t height);
		/// Fills every level. Changes the compute pipeline and the slots b0, t0, s0 and u0.
		/// @param image In the ShaderRead state, with the size given to resize(), which returned true.
		void update(rhi::CommandList& commandList, rhi::TextureHandle image);

		/// In the ShaderRead state outside of update(). Null until resize().
		[[nodiscard]] rhi::TextureHandle texture() const noexcept { return _texture; }
		[[nodiscard]] std::uint32_t levelCount() const noexcept { return _levelCount; }
		/// Whether update() was called since the size changed.
		[[nodiscard]] bool isFilled() const noexcept { return _isFilled; }

	private:
		explicit ImagePyramid(rhi::Device& device) : _device(device) {}

		rhi::Device& _device;
		rhi::TextureHandle _texture;
		rhi::TextureHandle _blurred;	// a level blurred from left to right only, in its corner; null with one level
		rhi::ComputePipelineHandle _halfPipeline;
		rhi::ComputePipelineHandle _blurPipeline;
		rhi::SamplerHandle _sampler;
		std::uint32_t _imageWidth = 0;
		std::uint32_t _imageHeight = 0;
		std::uint32_t _levelCount = 0;
		bool _isFilled = false;
	};
}
