#include "UI/Font.h"

#include <utility>

#include "IO/File.h"
#include "Logging/Logger.h"
#include "Text/Utf8.h"

// stb_truetype, compiled here and nowhere else: STBTT_STATIC keeps its functions inside this file.
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC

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
#include <stb_truetype.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#pragma warning(disable : 4505)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#pragma GCC diagnostic ignored "-Wunused-function"
#endif

namespace lattice::ui {
	struct Font::Data {
		std::vector<std::byte> file;	// info points into it: it must not change
		stbtt_fontinfo info{};
	};

	namespace {
		// The number of a character in this font. 0, the empty box, if the font does not have it.
		int glyphOf(const stbtt_fontinfo& info, char32_t character) noexcept
		{
			return stbtt_FindGlyphIndex(&info, static_cast<int>(character));
		}
	}

	Font::Font(std::unique_ptr<Data> data) noexcept
		: _data(std::move(data))
	{
	}

	// Here and not in the header: only this file knows what a Data is, and so how to destroy it.
	Font::~Font() = default;
	Font::Font(Font&& other) noexcept = default;
	Font& Font::operator=(Font&& other) noexcept = default;

	std::optional<Font> Font::load(const std::filesystem::path& path)
	{
		std::optional<std::vector<std::byte>> file = io::readFile(path);
		if (!file)
		{
			LATTICE_LOG_ERROR(Core, "Could not open font {}", io::toText(path));
			return std::nullopt;
		}
		return fromMemory(std::move(*file), io::toText(path));
	}

	std::optional<Font> Font::fromMemory(std::vector<std::byte> file, std::string_view name)
	{
		constexpr std::size_t kHeaderSize = 12;	// stb_truetype reads it without asking for the size

		auto data = std::make_unique<Data>();
		data->file = std::move(file);
		const auto* bytes = reinterpret_cast<const unsigned char*>(data->file.data());
		const int start = data->file.size() < kHeaderSize ? -1 : stbtt_GetFontOffsetForIndex(bytes, 0);
		if (start < 0 || stbtt_InitFont(&data->info, bytes, start) == 0)
		{
			LATTICE_LOG_ERROR(Core, "Could not read font {}: it is not a .ttf file", name);
			return std::nullopt;
		}
		return Font(std::move(data));
	}

	float Font::ascent(float size) const noexcept
	{
		int ascent = 0;
		stbtt_GetFontVMetrics(&_data->info, &ascent, nullptr, nullptr);
		return static_cast<float>(ascent) * stbtt_ScaleForMappingEmToPixels(&_data->info, size);
	}

	float Font::lineHeight(float size) const noexcept
	{
		int ascent = 0;
		int descent = 0;	// below the baseline: negative
		int gap = 0;
		stbtt_GetFontVMetrics(&_data->info, &ascent, &descent, &gap);
		return static_cast<float>(ascent - descent + gap) * stbtt_ScaleForMappingEmToPixels(&_data->info, size);
	}

	float Font::advance(char32_t character, float size) const noexcept
	{
		int advance = 0;
		stbtt_GetGlyphHMetrics(&_data->info, glyphOf(_data->info, character), &advance, nullptr);
		return static_cast<float>(advance) * stbtt_ScaleForMappingEmToPixels(&_data->info, size);
	}

	float Font::kerning(char32_t left, char32_t right, float size) const noexcept
	{
		const int kerning = stbtt_GetGlyphKernAdvance(&_data->info, glyphOf(_data->info, left), glyphOf(_data->info, right));
		return static_cast<float>(kerning) * stbtt_ScaleForMappingEmToPixels(&_data->info, size);
	}

	float Font::width(std::string_view text, float size) const noexcept
	{
		float pen = 0.0f;
		char32_t previous = 0;
		while (!text.empty())
		{
			const char32_t character = text::takeCharacter(text);
			if (previous != 0)
				pen += kerning(previous, character, size);
			pen += advance(character, size);
			previous = character;
		}
		return pen;
	}

	GlyphImage Font::draw(char32_t character, float size) const
	{
		const float scale = stbtt_ScaleForMappingEmToPixels(&_data->info, size);
		const int glyph = glyphOf(_data->info, character);

		int left = 0;
		int top = 0;
		int right = 0;
		int bottom = 0;
		stbtt_GetGlyphBitmapBox(&_data->info, glyph, scale, scale, &left, &top, &right, &bottom);
		const int width = right - left;
		const int height = bottom - top;
		if (width <= 0 || height <= 0)
			return {};

		GlyphImage image;
		image.width = static_cast<std::uint32_t>(width);
		image.height = static_cast<std::uint32_t>(height);
		image.x = left;
		image.y = top;
		image.coverage.resize(std::size_t{ image.width } * image.height);
		stbtt_MakeGlyphBitmap(&_data->info, reinterpret_cast<unsigned char*>(image.coverage.data()), width, height, width, scale, scale, glyph);
		return image;
	}
}
