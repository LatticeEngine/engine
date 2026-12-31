#pragma once

/// @file
/// LogView: the log on the screen, with its filters (ADR-0029, section 11).

#include <array>
#include <memory>
#include <optional>

#include "Logging/Category.h"
#include "UI/LogLines.h"
#include "UI/Widget.h"

namespace lattice::logging {
	class LogHistory;
}

namespace lattice::ui {
	class Button;
	class Font;
	class TextField;

	/// The messages of the log and, above them, what chooses those that are shown: a button for each level, one for the category, and a
	/// text to find.
	///
	/// ```cpp
	/// const auto history = std::make_shared<logging::LogHistory>();
	/// Logger::getInstance().addSink(std::make_unique<logging::HistorySink>(history));	// first of all, to have every message
	/// panel.addChild<LogView>(font, history);
	/// ```
	///
	/// It has no background: put it in a Panel.
	class LogView : public Widget {
	public:
		/// @param font must outlive it.
		/// @pre history is not null.
		LogView(const Font& font, std::shared_ptr<const logging::LogHistory> history, const LogStyle& style = {});

		/// The messages below the filters.
		[[nodiscard]] LogLines& lines() noexcept { return *_lines; }

	private:
		// The buttons of the levels. The last one is for the errors and what is worse.
		static constexpr std::size_t kLevelButtons = 4;

		void toggleLevel(std::size_t button);
		// All of them, then each one, then all of them again.
		void nextCategory();
		// Makes the buttons say what the filter is.
		void updateButtons();

		// Children, or below them.
		std::array<Button*, kLevelButtons> _levels{};
		Button* _category;
		TextField* _text;
		LogLines* _lines;
	};
}
