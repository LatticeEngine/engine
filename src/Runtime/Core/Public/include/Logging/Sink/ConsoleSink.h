#pragma once

/// @file
/// The log sink that writes to the console, in colour (ADR-0004).

#include <string_view>

#include "Logging/Sink/Sink.h"

namespace lattice::logging
{
	/// Writes log messages to the standard output, one colour per level.
	///
	/// Line format: `timestamp - [LEVEL] - [CATEGORY] - message`. Error and Critical messages
	/// are flushed at once, so that they reach the console even if the program crashes right after.
	class ConsoleSink : public Sink {
	public:
		/// On Windows, enables the console's ANSI colour codes (virtual terminal processing).
		ConsoleSink();

		void write(Level level, Category category, std::string_view msg, std::string_view timestamp) override;

		/// The ANSI escape sequence that sets the colour of a level.
		static std::string_view getColorCode(Level level);

	private:
		static constexpr std::string_view _reset = "\033[0m";
	};
}
