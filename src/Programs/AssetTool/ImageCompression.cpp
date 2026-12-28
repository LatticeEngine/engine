#include "AssetTool/ImageCompression.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <cstdint>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

#include "LatticeAssert.h"

#include "bc7enc.h"
#include "rgbcx.h"

namespace lattice::assettool {
	namespace {
		using image::Image;

		constexpr std::uint32_t kBlock = 4;
		constexpr std::size_t kBlockBytes = 16;

		using BlockPixels = std::array<std::byte, kBlock * kBlock * 4>;

		/// The tables of the two libraries, which their functions then only read.
		void initialise()
		{
			static std::once_flag once;
			std::call_once(once, [] {
				bc7enc_compress_block_init();
				rgbcx::init();
			});
		}

		/// The pixels of a block. Beyond the edge of a small level, the last pixel goes on: it is never seen, and
		/// costs nothing to compress.
		BlockPixels pixelsOf(const Image& image, std::size_t level, std::uint32_t column, std::uint32_t row)
		{
			const std::uint32_t width = image.levelWidth(level);
			const std::uint32_t height = image.levelHeight(level);
			// Pointers: in Debug, the iterators of a vector share a lock, and the threads would wait for each other.
			const std::byte* source = image.levels[level].data();
			BlockPixels pixels;
			std::byte* out = pixels.data();
			for (std::uint32_t y = 0; y < kBlock; ++y)
				for (std::uint32_t x = 0; x < kBlock; ++x) {
					const std::size_t place = std::size_t{ std::min(row * kBlock + y, height - 1) } * width + std::min(column * kBlock + x, width - 1);
					std::memcpy(out, source + place * 4, 4);
					out += 4;
				}
			return pixels;
		}

		/// FNV-1a, on 64 bits.
		std::uint64_t hashOf(const asset::MotifTexture& texture) noexcept
		{
			std::uint64_t hash = 14695981039346656037u;
			const auto add = [&hash](std::uint64_t value) { hash = (hash ^ value) * 1099511628211u; };
			add(static_cast<std::uint64_t>(texture.format));
			add(texture.width);
			add(texture.height);
			for (const std::vector<std::byte>& level : texture.levels)
				for (const std::byte value : std::span(level.data(), level.size()))
					add(std::to_integer<std::uint64_t>(value));
			return hash;
		}

		/// Calls work(0) to work(count - 1), on several threads.
		template<typename Work>
		void inParallel(std::uint32_t count, const Work& work)
		{
			std::atomic<std::uint32_t> next{ 0 };
			const auto run = [&] {
				for (std::uint32_t i = next++; i < count; i = next++)
					work(i);
			};
			// This thread works too: a small level starts no other one.
			std::vector<std::jthread> threads(std::min(std::max(std::thread::hardware_concurrency(), 1u), count) - 1);
			for (std::jthread& thread : threads)
				thread = std::jthread(run);
			run();
		}
	}

	asset::MotifTexture compressImage(const Image& image, ImageContent content)
	{
		LATTICE_ASSERT(!image.levels.empty() && !needsResize(image), Asset, "compressImage needs an image made by prepareImage");
		initialise();

		const bool isColor = image.colorSpace == image::ColorSpace::Srgb;
		asset::MotifTexture result;
		result.width = image.width;
		result.height = image.height;
		result.format = content == ImageContent::Normals ? rhi::Format::BC5Unorm : isColor ? rhi::Format::BC7UnormSrgb : rhi::Format::BC7Unorm;

		bc7enc_compress_block_params settings;
		bc7enc_compress_block_params_init(&settings);
		if (!isColor)	// each channel is a value of its own: none matters more
			bc7enc_compress_block_params_init_linear_weights(&settings);

		result.levels.reserve(image.levels.size());
		for (std::size_t level = 0; level < image.levels.size(); ++level) {
			const std::uint32_t columns = (image.levelWidth(level) + kBlock - 1) / kBlock;
			const std::uint32_t rows = (image.levelHeight(level) + kBlock - 1) / kBlock;
			std::vector<std::byte>& blocks = result.levels.emplace_back(std::size_t{ columns } * rows * kBlockBytes);
			inParallel(rows, [&](std::uint32_t row) {
				for (std::uint32_t column = 0; column < columns; ++column) {
					const BlockPixels pixels = pixelsOf(image, level, column, row);
					std::byte* block = blocks.data() + (std::size_t{ row } * columns + column) * kBlockBytes;
					if (content == ImageContent::Normals)
						rgbcx::encode_bc5_hq(block, reinterpret_cast<const std::uint8_t*>(pixels.data()));
					else
						bc7enc_compress_block(block, pixels.data(), &settings);
				}
			});
		}
		result.hash = hashOf(result);
		return result;
	}
}
