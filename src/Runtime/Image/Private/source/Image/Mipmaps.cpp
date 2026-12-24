#include "Image/Image.h"

#include <array>
#include <utility>

#include "LatticeAssert.h"
#include "Math/Color.h"

namespace lattice::image {
	namespace {
		// The pixels of the level above that one pixel covers along one axis, and the part of the
		// average each one makes. 2 pixels, or up to 4 when the size is odd: 5 pixels become 2, each
		// covering two and a half.
		struct Coverage {
			std::uint32_t first{ 0 };
			std::uint32_t count{ 0 };
			std::array<float, 4> weights{};
		};

		// The coverage of each of the size pixels of an axis, over the sizeAbove ones of the level above.
		std::vector<Coverage> coverAxis(std::uint32_t sizeAbove, std::uint32_t size)
		{
			// In units of 1/size of a pixel above, everything is a whole number: a pixel covers
			// sizeAbove units, a pixel above is size units wide.
			std::vector<Coverage> coverage(size);
			for (std::uint32_t i = 0; i < size; ++i)
			{
				const std::uint32_t begin = i * sizeAbove;
				const std::uint32_t end = begin + sizeAbove;
				Coverage& c = coverage[i];
				c.first = begin / size;
				for (std::uint32_t above = c.first; above * size < end; ++above)
				{
					const std::uint32_t overlap = std::min(end, (above + 1) * size) - std::max(begin, above * size);
					c.weights[c.count++] = static_cast<float>(overlap) / static_cast<float>(sizeAbove);
				}
			}
			return coverage;
		}

		// The linear value of each of the 256 values of an sRGB byte: computed once.
		const std::array<float, 256>& srgbTable()
		{
			static const std::array<float, 256> table = [] {
				std::array<float, 256> values{};
				for (std::size_t i = 0; i < values.size(); ++i)
					values[i] = math::srgbToLinear(static_cast<float>(i) / 255.0f);
				return values;
			}();
			return table;
		}

		// From [0, 1] to a byte, to the nearest.
		std::byte toByte(float value)
		{
			return static_cast<std::byte>(static_cast<int>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f));
		}
	}

	void generateMips(Image& image)
	{
		LATTICE_ASSERT(!image.levels.empty() && image.width > 0 && image.height > 0 && image.levels[0].size() == std::size_t{ image.width } * image.height * 4, Core, "generateMips needs an image with its level 0");

		const bool srgb = image.colorSpace == ColorSpace::Srgb;
		const std::array<float, 256>& toLinear = srgbTable();
		image.levels.resize(1);

		for (std::size_t level = 1; image.levelWidth(level - 1) > 1 || image.levelHeight(level - 1) > 1; ++level)
		{
			const std::uint32_t widthAbove = image.levelWidth(level - 1);
			const std::vector<Coverage> columns = coverAxis(widthAbove, image.levelWidth(level));
			const std::vector<Coverage> rows = coverAxis(image.levelHeight(level - 1), image.levelHeight(level));
			const std::vector<std::byte>& above = image.levels[level - 1];

			std::vector<std::byte> pixels;
			pixels.reserve(columns.size() * rows.size() * 4);
			for (const Coverage& row : rows)
			{
				for (const Coverage& column : columns)
				{
					std::array<float, 4> sum{};
					for (std::uint32_t y = 0; y < row.count; ++y)
					{
						for (std::uint32_t x = 0; x < column.count; ++x)
						{
							const std::size_t start = (std::size_t{ row.first + y } * widthAbove + column.first + x) * 4;
							const float weight = row.weights[y] * column.weights[x];
							for (std::size_t channel = 0; channel < 4; ++channel)
							{
								const std::size_t value = std::to_integer<std::size_t>(above[start + channel]);
								const bool isColor = srgb && channel < 3;	// alpha is not a colour
								sum[channel] += weight * (isColor ? toLinear[value] : static_cast<float>(value) / 255.0f);
							}
						}
					}
					for (std::size_t channel = 0; channel < 4; ++channel)
						pixels.push_back(toByte(srgb && channel < 3 ? math::linearToSrgb(sum[channel]) : sum[channel]));
				}
			}
			image.levels.push_back(std::move(pixels));
		}
	}
}
