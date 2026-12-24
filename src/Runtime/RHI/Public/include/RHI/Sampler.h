#pragma once

/// @file
/// Samplers: how shaders read a texture between its pixels and outside it, described by a
/// SamplerDesc and created by Device::createSampler (ADR-0020, section 3).

#include <cstdint>

namespace lattice::rhi {
	/// The largest SamplerDesc::maxAnisotropy: the limit of Direct3D 12.
	inline constexpr std::uint32_t kMaxAnisotropy = 16;

	/// How a value is made from the closest ones.
	enum class Filter : std::uint8_t {
		Nearest = 0,	///< the closest one: sharp pixels
		Linear = 1		///< a blend of the closest ones: smooth
	};

	/// What a shader reads outside the texture, when a coordinate is not in [0, 1].
	enum class AddressMode : std::uint8_t {
		Repeat = 0,		///< the texture again, as tiles
		Clamp = 1,		///< the pixel at the edge
		Mirror = 2		///< the texture again, one tile in two reversed
	};

	/// Everything needed to create a sampler. Two equal descriptions give the same sampler.
	struct SamplerDesc {
		Filter filter{ Filter::Linear };				///< between the pixels of a level
		Filter mipFilter{ Filter::Linear };				///< between two levels
		AddressMode addressU{ AddressMode::Repeat };	///< to the left and to the right
		AddressMode addressV{ AddressMode::Repeat };	///< above and below
		/// From 1 (off) to kMaxAnisotropy: how many samples keep a surface seen at a grazing angle
		/// sharp, such as a floor. Above 1, both filters must be Linear.
		std::uint32_t maxAnisotropy{ 1 };

		/// The same in every field.
		[[nodiscard]] constexpr bool operator==(const SamplerDesc&) const noexcept = default;
	};
}
