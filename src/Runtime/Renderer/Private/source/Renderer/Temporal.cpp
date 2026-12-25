#include "Renderer/Temporal.h"

#include <algorithm>
#include <cmath>

namespace lattice::renderer {
	namespace {
		// index written in this base, its digits put after the point in the other order: each new number
		// falls in the largest gap left by the ones before.
		float halton(std::uint32_t index, std::uint32_t base)
		{
			float result = 0.0f;
			float digit = 1.0f;
			for (; index > 0; index /= base) {
				digit /= static_cast<float>(base);
				result += digit * static_cast<float>(index % base);
			}
			return result;
		}
	}

	std::uint32_t scaledSize(std::uint32_t window, float scale) noexcept
	{
		return std::max(1u, static_cast<std::uint32_t>(std::lround(static_cast<float>(window) * scale)));
	}

	std::uint32_t jitterCount(float scale) noexcept
	{
		// A little less than the exact value: 8 / 1 must stay 8 whatever the rounding.
		return static_cast<std::uint32_t>(std::ceil(8.0f / (scale * scale) - 0.001f));
	}

	math::Vec2 jitterAt(std::uint32_t index) noexcept
	{
		// From 1: the number 0 of the sequence is a corner.
		return math::Vec2(halton(index + 1, 2) - 0.5f, halton(index + 1, 3) - 0.5f);
	}

	float mipBiasFor(float scale) noexcept
	{
		return std::round(std::log2(scale) * 4.0f) / 4.0f;
	}
}
