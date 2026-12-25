#include "Renderer/Exposure.h"

#include <algorithm>
#include <cmath>

namespace lattice::renderer {
	std::optional<float> measureExposure(const Histogram& histogram) noexcept
	{
		double total = 0.0;
		for (const std::uint32_t count : histogram)
			total += count;
		if (total == 0.0)
			return std::nullopt;

		// The pixels, from the darkest to the brightest, are numbered from 0 to total: only the ones between
		// low and high count. These limits often cut a step in two.
		const double low = total * 0.1;
		const double high = total * 0.9;
		constexpr double kStep = (kHistogramMax - kHistogramMin) / kHistogramSteps;
		double passed = 0.0;
		double sum = 0.0;
		for (std::uint32_t i = 0; i < kHistogramSteps; ++i) {
			const double next = passed + histogram[i];
			const double kept = std::min(next, high) - std::max(passed, low);
			if (kept > 0.0)
				sum += kept * (kHistogramMin + (i + 0.5) * kStep);	// the middle of the step
			passed = next;
		}
		return static_cast<float>(sum / (high - low));
	}

	float approachExposure(float current, float target, float toBright, float toDark, float seconds) noexcept
	{
		const float most = (target > current ? toBright : toDark) * seconds;
		if (std::abs(target - current) <= most)
			return target;
		return target > current ? current + most : current - most;
	}
}
