#pragma once

/// @file
/// Font: the letters of a .ttf file, measured and drawn (ADR-0029, section 7).

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace lattice::ui {
	/// The image of one letter.
	///
	/// The pen is on the line that the letters stand on, the baseline, where the letter starts. y goes down, so what is above the
	/// line has a negative y.
	struct GlyphImage {
		std::uint32_t width{ 0 };		///< in pixels; 0 for a letter that shows nothing, as a space
		std::uint32_t height{ 0 };
		std::int32_t x{ 0 };			///< from the pen to the left side of the image, in pixels
		std::int32_t y{ 0 };			///< from the pen to the top of the image: negative for most letters
		/// How much of each pixel the letter covers, from 0 to 255: one byte per pixel, rows from top to bottom.
		std::vector<std::byte> coverage;
	};

	/// The letters of a .ttf file. They are shapes, not images: any size can be drawn.
	///
	/// A size is the one of the design tools and of the web, in pixels: 16 for a text that is easy to read. A capital is about 0.7 times
	/// as high.
	///
	/// A character that the font does not have is an empty box, with a width of its own.
	///
	/// Only for the files of the game: the reader is not made for a file that wants to do harm.
	class Font {
	public:
		/// Opens a .ttf file.
		/// @return Nothing if it fails; the reason is in the log, in category Core.
		[[nodiscard]] static std::optional<Font> load(const std::filesystem::path& path);
		/// The same from the bytes of such a file, which it keeps. name is for the log.
		[[nodiscard]] static std::optional<Font> fromMemory(std::vector<std::byte> file, std::string_view name);

		~Font();
		Font(Font&& other) noexcept;
		Font& operator=(Font&& other) noexcept;
		Font(const Font&) = delete;
		Font& operator=(const Font&) = delete;

		// All in pixels, for letters of this size. A size must be above 0.

		/// From the top of a line of text to its baseline: room for a capital with its accent.
		[[nodiscard]] float ascent(float size) const noexcept;
		/// From one line of text to the next one.
		[[nodiscard]] float lineHeight(float size) const noexcept;
		/// How far the pen moves after a letter. It is not the width of its image: a space moves it too.
		[[nodiscard]] float advance(char32_t character, float size) const noexcept;
		/// To add between two letters that follow each other: negative when they fit together, as A and V. Most often 0.
		[[nodiscard]] float kerning(char32_t left, char32_t right, float size) const noexcept;
		/// The width of a line of text, in UTF-8: what DrawList::addText returns, without drawing anything.
		[[nodiscard]] float width(std::string_view text, float size) const noexcept;
		/// Draws a letter. Slow: keep the image.
		[[nodiscard]] GlyphImage draw(char32_t character, float size) const;

	private:
		// The bytes of the file, and what stb_truetype knows of it: hidden, so that only Font.cpp sees stb_truetype.
		struct Data;

		explicit Font(std::unique_ptr<Data> data) noexcept;

		std::unique_ptr<Data> _data;	// always there, except after a move
	};
}
