#pragma once

#include <gtest/gtest.h>

#include <cstdint>

#include "Math/Vector.h"

// Shared by the geometry tests (ADR-0010, ADR-0011).
namespace lattice::geometry::test {
	// Small deterministic generator, the same on every compiler (std distributions are not).
	class Random {
	public:
		explicit Random(std::uint32_t seed) : state(seed) {}

		std::uint32_t next()
		{
			state = state * 1664525u + 1013904223u;
			return state >> 8;
		}

		// In [lo, hi].
		float uniform(float lo, float hi)
		{
			return lo + (hi - lo) * static_cast<float>(next() & 0xFFFF) / 65535.0f;
		}

	private:
		std::uint32_t state;
	};

	inline ::testing::AssertionResult vecNear(const math::Vec3& actual, const math::Vec3& expected, float epsilon = 1e-5f)
	{
		if (actual.nearlyEqual(expected, epsilon))
			return ::testing::AssertionSuccess();
		return ::testing::AssertionFailure() << actual << " is not near " << expected;
	}
}
