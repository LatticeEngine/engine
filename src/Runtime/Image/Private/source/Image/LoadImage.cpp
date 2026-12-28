#include "Image/Image.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <utility>

#include "Logging/Logger.h"

// stb_image, compiled here and nowhere else: STB_IMAGE_STATIC keeps its functions inside this file.
// It gets bytes already read (no stdio), and only the formats of ADR-0020 are compiled.
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_TGA
#define STBI_ONLY_BMP
#define STBI_FAILURE_USERMSG		// messages for people, not for the authors of stb_image
#define STBI_MAX_DIMENSIONS 16384	// the largest texture of the engine

// Its code does not follow the engine's warnings. 4505, on functions nobody calls, comes at the end
// of the file: it stays off.
#if defined(_MSC_VER)
#pragma warning(push, 0)
#pragma warning(disable : 4505)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include <stb_image.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#pragma warning(disable : 4505)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#pragma GCC diagnostic ignored "-Wunused-function"
#endif

namespace lattice::image {
	namespace {
		// The path for the log, in UTF-8. path::string() throws on a character that the language of
		// Windows does not have.
		std::string toUtf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}

		// The whole file. Nothing, after an error in the log, if it cannot be read.
		std::optional<std::vector<std::byte>> readFile(const std::filesystem::path& path)
		{
			// ate: start at the end, so that tellg() is the size.
			std::ifstream file(path, std::ios::binary | std::ios::ate);
			if (!file)
			{
				LATTICE_LOG_ERROR(Core, "Could not open image {}", toUtf8(path));
				return std::nullopt;
			}

			const std::streamoff size = file.tellg();
			std::vector<std::byte> bytes(static_cast<std::size_t>(std::max<std::streamoff>(size, 0)));
			file.seekg(0);
			if (!file.read(reinterpret_cast<char*>(bytes.data()), size))
			{
				LATTICE_LOG_ERROR(Core, "Could not read image {}", toUtf8(path));
				return std::nullopt;
			}
			return bytes;
		}

		// Frees the pixels stb_image allocated.
		struct StbDeleter {
			void operator()(stbi_uc* pixels) const noexcept { stbi_image_free(pixels); }
		};
	}

	std::optional<Image> loadImage(const std::filesystem::path& path, ColorSpace colorSpace)
	{
		const std::optional<std::vector<std::byte>> file = readFile(path);
		return file ? decodeImage(*file, toUtf8(path), colorSpace) : std::nullopt;
	}

	std::optional<Image> decodeImage(std::span<const std::byte> file, std::string_view name, ColorSpace colorSpace)
	{
		// stb_image takes the size as an int.
		if (file.empty() || file.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
		{
			LATTICE_LOG_ERROR(Core, "Could not load image {}: its size is {} bytes", name, file.size());
			return std::nullopt;
		}

		// 4: always red, green, blue, alpha, whatever the file has. A missing alpha is 255.
		int width = 0;
		int height = 0;
		int channelsInFile = 0;
		const std::unique_ptr<stbi_uc, StbDeleter> pixels(stbi_load_from_memory(
			reinterpret_cast<const stbi_uc*>(file.data()), static_cast<int>(file.size()), &width, &height, &channelsInFile, 4));
		if (!pixels)
		{
			LATTICE_LOG_ERROR(Core, "Could not load image {}: {}", name, stbi_failure_reason());
			return std::nullopt;
		}

		Image image;
		image.width = static_cast<std::uint32_t>(width);
		image.height = static_cast<std::uint32_t>(height);
		image.colorSpace = colorSpace;
		std::vector<std::byte>& level = image.levels.emplace_back(std::size_t{ image.width } * image.height * 4);
		std::memcpy(level.data(), pixels.get(), level.size());
		return image;
	}
}
