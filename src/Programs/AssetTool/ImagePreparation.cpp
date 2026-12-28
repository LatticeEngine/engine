#include "AssetTool/ImagePreparation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

#include "Math/Color.h"
#include "Math/Vector.h"

namespace lattice::assettool {
	namespace {
		using image::ColorSpace;
		using image::Image;
		using math::Vec3;

		constexpr std::uint32_t kBlock = 4;

		std::uint32_t closestMultiple(std::uint32_t size) noexcept
		{
			return std::max(kBlock, (size + kBlock / 2) / kBlock * kBlock);
		}

		float toFloat(std::byte value) noexcept { return static_cast<float>(std::to_integer<int>(value)) / 255.0f; }

		std::byte toByte(float value) noexcept
		{
			return static_cast<std::byte>(static_cast<int>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f));
		}

		/// The two pixels around a place along one axis, and how far it is from the first.
		struct Between {
			std::uint32_t first;
			std::uint32_t second;
			float part;
		};

		/// Where the middle of each pixel of the new size falls in the old one.
		std::vector<Between> placesOf(std::uint32_t oldSize, std::uint32_t newSize)
		{
			std::vector<Between> places(newSize);
			for (std::uint32_t i = 0; i < newSize; ++i) {
				const float place = (static_cast<float>(i) + 0.5f) * static_cast<float>(oldSize) / static_cast<float>(newSize) - 0.5f;
				const float inside = std::clamp(place, 0.0f, static_cast<float>(oldSize - 1));	// the edge goes on
				const auto first = static_cast<std::uint32_t>(inside);
				places[i] = { first, std::min(first + 1, oldSize - 1), inside - static_cast<float>(first) };
			}
			return places;
		}

		void normalise(std::vector<std::byte>& pixels)
		{
			for (std::size_t i = 0; i < pixels.size(); i += 4) {
				Vec3 normal(toFloat(pixels[i]) * 2.0f - 1.0f, toFloat(pixels[i + 1]) * 2.0f - 1.0f, toFloat(pixels[i + 2]) * 2.0f - 1.0f);
				const float length = normal.length();
				// Opposite normals leave nothing but the rounding of the bytes: the surface is then flat.
				normal = length > 0.02f ? normal * (1.0f / length) : Vec3(0.0f, 0.0f, 1.0f);
				pixels[i] = toByte(normal.x * 0.5f + 0.5f);
				pixels[i + 1] = toByte(normal.y * 0.5f + 0.5f);
				pixels[i + 2] = toByte(normal.z * 0.5f + 0.5f);
			}
		}

		/// visible[a]: the part of the pixels whose alpha is a or more. The last one, 256, is 0.
		std::array<double, 257> visibleParts(const std::vector<std::byte>& pixels)
		{
			std::array<std::size_t, 257> count{};
			for (std::size_t i = 3; i < pixels.size(); i += 4)
				++count[std::to_integer<std::size_t>(pixels[i])];
			std::array<double, 257> visible{};
			std::size_t sum = 0;
			for (std::size_t alpha = 256; alpha-- > 0;) {
				sum += count[alpha];
				visible[alpha] = static_cast<double>(sum) / (static_cast<double>(pixels.size()) / 4.0);
			}
			return visible;
		}

		/// Multiplies the alpha of a level so that the given part of its pixels reaches cutoff, a byte.
		void keepVisible(std::vector<std::byte>& pixels, double part, int cutoff)
		{
			const std::array<double, 257> visible = visibleParts(pixels);
			// The alpha that must become cutoff. Among equal ones, the closest to it: it changes the least.
			int best = cutoff;
			for (int alpha = 1; alpha <= 256; ++alpha) {
				const double error = std::abs(visible[static_cast<std::size_t>(alpha)] - part);
				const double bestError = std::abs(visible[static_cast<std::size_t>(best)] - part);
				if (error < bestError || (error == bestError && std::abs(alpha - cutoff) < std::abs(best - cutoff)))
					best = alpha;
			}
			if (best == cutoff)
				return;
			// Whole numbers, rounded down: best gives exactly cutoff, and best - 1 stays below.
			for (std::size_t i = 3; i < pixels.size(); i += 4)
				pixels[i] = static_cast<std::byte>(std::min(std::to_integer<int>(pixels[i]) * cutoff / best, 255));
		}
	}

	Image resizeImage(const Image& source, std::uint32_t width, std::uint32_t height)
	{
		const std::vector<Between> columns = placesOf(source.width, width);
		const std::vector<Between> rows = placesOf(source.height, height);
		const bool srgb = source.colorSpace == ColorSpace::Srgb;
		const std::vector<std::byte>& old = source.levels[0];

		// Averages are made on linear values, as in image::generateMips.
		const auto read = [&](std::uint32_t x, std::uint32_t y, std::size_t channel) {
			const float value = toFloat(old[(std::size_t{ y } * source.width + x) * 4 + channel]);
			return srgb && channel < 3 ? math::srgbToLinear(value) : value;
		};

		Image result;
		result.width = width;
		result.height = height;
		result.colorSpace = source.colorSpace;
		std::vector<std::byte>& pixels = result.levels.emplace_back();
		pixels.reserve(std::size_t{ width } * height * 4);
		for (const Between& row : rows)
			for (const Between& column : columns)
				for (std::size_t channel = 0; channel < 4; ++channel) {
					const float top = std::lerp(read(column.first, row.first, channel), read(column.second, row.first, channel), column.part);
					const float bottom = std::lerp(read(column.first, row.second, channel), read(column.second, row.second, channel), column.part);
					const float value = std::lerp(top, bottom, row.part);
					pixels.push_back(toByte(srgb && channel < 3 ? math::linearToSrgb(value) : value));
				}
		return result;
	}

	bool needsResize(const Image& image) noexcept
	{
		return image.width % kBlock != 0 || image.height % kBlock != 0;
	}

	Image prepareImage(Image source, const PrepareOptions& options)
	{
		Image result = needsResize(source) ? resizeImage(source, closestMultiple(source.width), closestMultiple(source.height)) : std::move(source);
		image::generateMips(result);

		// Once all the levels are made: each is then the average of the normals of the image, not of averages
		// made longer.
		if (options.content == ImageContent::Normals)
			for (std::vector<std::byte>& level : result.levels)
				normalise(level);

		if (options.alphaCutoff) {
			const int cutoff = std::clamp(static_cast<int>(std::ceil(*options.alphaCutoff * 255.0f)), 1, 255);
			const double part = visibleParts(result.levels[0])[static_cast<std::size_t>(cutoff)];
			for (std::size_t level = 1; level < result.levels.size(); ++level)
				keepVisible(result.levels[level], part, cutoff);
		}
		return result;
	}
}
