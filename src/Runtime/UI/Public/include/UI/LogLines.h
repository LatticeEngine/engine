#pragma once

/// @file
/// LogLines: the messages of the log, one under the other (ADR-0029, section 11).

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Logging/Category.h"
#include "Logging/Level.h"
#include "Logging/LogHistory.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "UI/Widget.h"

namespace lattice::ui {
	class Font;
	class ScrollBar;

	/// Which messages are shown: those that pass the three tests.
	struct LogFilter {
		std::array<bool, 5> levels{ true, true, true, true, true };	///< in the order of logging::Level
		std::optional<logging::Category> category;					///< nothing: all of them
		std::string text;	///< that the message must contain; A and a are the same, but not two letters with an accent. Empty: any message

		/// Whether entry passes the three tests.
		[[nodiscard]] bool accepts(const logging::LogEntry& entry) const;
	};

	/// How LogLines looks. The colours are as for DrawList::addRect.
	struct LogStyle {
		float size{ 13.0f };	///< of the letters, in pixels
		std::array<math::Vec4, 5> levels{		// in the order of logging::Level
			math::srgbToLinear(math::Vec4(0.78f, 0.52f, 0.76f, 1.0f)),
			math::srgbToLinear(math::Vec4(0.83f, 0.85f, 0.88f, 1.0f)),
			math::srgbToLinear(math::Vec4(0.95f, 0.70f, 0.25f, 1.0f)),
			math::srgbToLinear(math::Vec4(1.00f, 0.42f, 0.40f, 1.0f)),
			math::srgbToLinear(math::Vec4(1.00f, 0.20f, 0.20f, 1.0f)),
		};
		math::Vec4 details{ math::srgbToLinear(math::Vec4(1.0f, 1.0f, 1.0f, 0.42f)) };	///< the time and the category
		math::Vec4 selected{ math::srgbToLinear(math::Vec4(0.25f, 0.48f, 0.90f, 0.40f)) };	///< behind the selected lines
	};

	/// The messages of a LogHistory: the time, the category, then the text in the colour of its level. A message that has several lines
	/// takes as many.
	///
	/// It shows the end, and stays there when messages come, until the user goes up. Going back to the end follows it again.
	///
	/// A click selects a line, moving the mouse selects more of them. Then Ctrl+C copies them, Ctrl+A selects them all, and the arrows,
	/// Page Up, Page Down, Home and End move.
	///
	/// Only the lines that are seen are drawn: 10,000 messages cost no more than 30. A line that is too long is cut on the right;
	/// a copy has all of it.
	class LogLines : public Widget {
	public:
		/// @param font must outlive it.
		/// @param history the messages. Read once per frame, when the widgets are measured.
		/// @pre history is not null.
		LogLines(const Font& font, std::shared_ptr<const logging::LogHistory> history, const LogStyle& style = {});

		[[nodiscard]] const LogFilter& filter() const noexcept { return _filter; }
		/// Changes which messages are shown, goes to the end and selects nothing.
		void setFilter(LogFilter filter);

		/// How many lines pass the filter, seen or not.
		[[nodiscard]] std::size_t lineCount() const noexcept { return _lines.size(); }
		/// The text of a line, from 0 to lineCount() - 1. Only valid until the next frame.
		[[nodiscard]] std::string_view line(std::size_t index) const;
		/// Whether it shows the end, and stays there.
		[[nodiscard]] bool isFollowing() const noexcept { return _isFollowing; }
		/// The selected lines, as in the log file: with the date, the level and the category. Empty if there is none.
		[[nodiscard]] std::string selectedText() const;

	protected:
		math::Vec2 onMeasure() override;
		void onArrange() override;
		void onDraw(const Canvas& canvas) override;
		bool onMousePressed(platform::MouseButton button, const math::Vec2& position) override;
		void onMouseDragged(const math::Vec2& position) override;
		bool onMouseWheel(float notches) override;
		[[nodiscard]] bool wantsKeyboard() const noexcept override { return true; }
		bool onKeyPressed(platform::Key key, const Modifiers& modifiers) override;

	private:
		/// A line on the screen: a message, or a part of one.
		struct Line {
			std::uint64_t entry;	// its message, from the first one that was read
			std::size_t start;		// in the message, in bytes
			std::size_t length;
		};
		/// Two lines and all those between, in any order. From the first line that was made, so that forgetting the oldest changes nothing.
		struct Selection {
			std::uint64_t from;	// where the mouse went down
			std::uint64_t to;
		};

		[[nodiscard]] const logging::LogEntry& entryOf(const Line& line) const;
		// Copies what is new in the history, and forgets as many of the oldest.
		void read();
		// Adds the lines of a message, if it passes the filter.
		void addLines(std::uint64_t entry);
		// The line at this height of the window, counted from 0. It can be before the first one or after the last one.
		[[nodiscard]] std::ptrdiff_t lineAt(float y) const noexcept;
		// Scrolls as little as possible, so that all of the line is seen.
		void show(std::size_t index) noexcept;

		const Font* _font;
		std::shared_ptr<const logging::LogHistory> _history;
		LogStyle _style;
		LogFilter _filter;
		ScrollBar* _bar;	// a child
		float _lineHeight;	// in whole pixels
		float _timeWidth;	// of the columns, with the space after them
		float _categoryWidth;

		std::uint64_t _position{ 0 };				// in the history
		std::vector<logging::LogEntry> _incoming;	// kept to avoid an allocation per frame
		std::deque<logging::LogEntry> _entries;		// all of them, shown or not: the filter can change
		std::uint64_t _firstEntry{ 0 };				// the number of _entries[0]
		std::deque<Line> _lines;					// those that pass the filter
		std::uint64_t _firstLine{ 0 };				// the number of _lines[0]

		bool _isFollowing{ true };
		float _placed{ 0.0f };	// the offset of _bar at the last frame: another one means that the user moved it
		std::optional<Selection> _selection;
	};
}
