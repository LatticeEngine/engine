#pragma once

/// @file
/// AtmosphereImages: the sky, computed by the GPU (ADR-0025, section 3). After Sebastien Hillaire, "A Scalable and
/// Production Ready Sky and Atmosphere Rendering Technique" (2020).

#include <cstdint>
#include <memory>
#include <optional>

#include "Math/Vector.h"
#include "RHI/Handle.h"

namespace lattice::rhi {
	class CommandList;
	class Device;
}

namespace lattice::renderer {
	/// What the sky depends on.
	struct AtmosphereState {
		math::Vec3 groundColor{ 0.3f, 0.3f, 0.3f };	///< the part of the light the planet sends back
		float haze{ 1.0f };			///< how much dust is in the air
		float sunCosine{ 1.0f };	///< of the angle between the sun and the vertical: 1 above the head, 0 at the horizon
		float height{ 0.0f };		///< of the camera above the ground, in kilometres, from 0 to kAirHeight

		/// The same in every field.
		[[nodiscard]] bool operator==(const AtmosphereState&) const noexcept = default;
	};

	/// Owns the three images of the sky, for a sun of 1 lux above the air: multiply what they give by the real one.
	/// They are RGBA16Float storage textures, in the ShaderRead state outside of update().
	class AtmosphereImages {
	public:
		static constexpr std::uint32_t kTransmittanceWidth = 256;	///< by angle
		static constexpr std::uint32_t kTransmittanceHeight = 64;	///< by height
		static constexpr std::uint32_t kScatteredSize = 32;			///< by angle of the sun, and by height
		static constexpr std::uint32_t kViewWidth = 192;			///< by angle around the vertical, from the sun to its opposite
		static constexpr std::uint32_t kViewHeight = 108;			///< from the zenith to the horizon, then from there straight down

		/// nullptr on failure; the reason is in the log. device must outlive it.
		[[nodiscard]] static std::unique_ptr<AtmosphereImages> create(rhi::Device& device);
		~AtmosphereImages();

		AtmosphereImages(const AtmosphereImages&) = delete;
		AtmosphereImages& operator=(const AtmosphereImages&) = delete;

		/// Computes the images that state changes, and no other. Once it returns more than 0, commandList must be
		/// submitted. Changes the compute pipeline and the slots b0, t0, t1, s0 and u0.
		/// @return How many images are computed: 0 when nothing changed, 1 when only the sun or the camera moved.
		std::uint32_t update(rhi::CommandList& commandList, const AtmosphereState& state);

		/// The part of the light left from a height to space.
		[[nodiscard]] rhi::TextureHandle transmittance() const noexcept { return _transmittance; }
		/// The light that was scattered two times or more, the same in every direction.
		[[nodiscard]] rhi::TextureHandle scattered() const noexcept { return _scattered; }
		/// The sky and the ground around the camera, without the disc of the sun: a luminance, in cd/m2 for 1 lux.
		[[nodiscard]] rhi::TextureHandle view() const noexcept { return _view; }

	private:
		explicit AtmosphereImages(rhi::Device& device) : _device(device) {}
		// Runs pipeline over an image, which it writes whole.
		void compute(rhi::CommandList& commandList, rhi::ComputePipelineHandle pipeline, rhi::TextureHandle image, std::uint32_t width, std::uint32_t height);

		rhi::Device& _device;
		rhi::TextureHandle _transmittance;
		rhi::TextureHandle _scattered;
		rhi::TextureHandle _view;
		rhi::ComputePipelineHandle _transmittancePipeline;
		rhi::ComputePipelineHandle _scatteredPipeline;
		rhi::ComputePipelineHandle _viewPipeline;
		rhi::SamplerHandle _sampler;
		std::optional<AtmosphereState> _computed;	// what the images hold
	};
}
