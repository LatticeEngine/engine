#pragma once

/// @file
/// SkyLight: the light the objects receive from the sky, computed by the GPU (ADR-0025, section 4).

#include <cstdint>
#include <memory>

#include "Math/Vector.h"
#include "RHI/Handle.h"

namespace lattice::rhi {
	class CommandList;
	class Device;
}

namespace lattice::renderer {
	/// Owns what the surfaces read to be lit by the sky, for a sun of 1 lux above the air: multiply what they give by the
	/// real one. They are RGBA16Float storage textures, in the ShaderRead state outside of update().
	class SkyLight {
	public:
		static constexpr std::uint32_t kCubeSize = 128;		///< of a face, in pixels
		/// From a mirror to a roughness of 1, regularly. The last faces are 4 x 4: with fewer pixels, their edges would show.
		static constexpr std::uint32_t kCubeLevels = 6;
		static constexpr std::uint32_t kColorCount = 9;		///< in one row
		static constexpr std::uint32_t kTableSize = 64;		///< by angle, and by roughness

		/// nullptr on failure; the reason is in the log. device must outlive it.
		[[nodiscard]] static std::unique_ptr<SkyLight> create(rhi::Device& device);
		~SkyLight();

		SkyLight(const SkyLight&) = delete;
		SkyLight& operator=(const SkyLight&) = delete;

		/// Computes table(), once: the reflections of the screen need it without any sky. commandList must be submitted. Changes
		/// the compute pipeline and the slot u0.
		void prepareTable(rhi::CommandList& commandList);
		/// Computes the cube and the colours again, and table() the first time, if the sky or the sun is not where it was. If it returns true,
		/// commandList must be submitted. Changes the compute pipeline and the slots b0, t0, s0 and u0 to u4.
		/// @param view AtmosphereImages::view(), in the ShaderRead state.
		/// @param isNewView Whether view changed since the last call.
		/// @param toSun Of length 1. The view does not know which side of the world the sun is on.
		/// @param height Of the camera, as in AtmosphereState.
		bool update(rhi::CommandList& commandList, rhi::TextureHandle view, bool isNewView, const math::Vec3& toSun, float height);

		/// The sky without the disc of the sun, seen in each direction, for a surface more and more rough.
		[[nodiscard]] rhi::TextureHandle cube() const noexcept { return _cube; }
		/// The light received by a surface that faces each side, divided by pi: spherical harmonics, already multiplied by
		/// everything that does not depend on the direction. See latticeSkyFrom in Shaders/SkyLighting.hlsli.
		[[nodiscard]] rhi::TextureHandle colors() const noexcept { return _colors; }
		/// How much light a surface reflects in a white sky, by angle and by roughness: the part multiplied by its colour
		/// seen from the front, and the part added.
		[[nodiscard]] rhi::TextureHandle table() const noexcept { return _table; }

	private:
		static constexpr std::uint32_t kCopyLevels = 4;

		explicit SkyLight(rhi::Device& device) : _device(device) {}

		rhi::Device& _device;
		rhi::TextureHandle _cube;
		rhi::TextureHandle _copies;		// the sky, in kCopyLevels sizes: what the rough levels of _cube are made of
		rhi::TextureHandle _colors;
		rhi::TextureHandle _table;
		rhi::ComputePipelineHandle _cubePipeline;
		rhi::ComputePipelineHandle _blurPipeline;
		rhi::ComputePipelineHandle _colorsPipeline;
		rhi::ComputePipelineHandle _tablePipeline;
		rhi::SamplerHandle _sampler;
		bool _hasTable = false;
		bool _isFilled = false;		// the cube and the colours
		math::Vec3 _toSun;			// what the cube and the colours were computed for
	};
}
