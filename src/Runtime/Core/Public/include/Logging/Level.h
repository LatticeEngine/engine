#pragma once

/// @file
/// The severity of a log message (ADR-0004).

#include <cstdint>
#include <string_view>

namespace lattice::logging {
	/// The severity of a log message, from least to most severe.
	///
	/// The logger keeps every message whose level is at least its minimum level
	/// (Logger::setMinLevel).
	/// @note PascalCase values on purpose: `<windows.h>` defines an `ERROR` macro.
	enum class Level : std::uint8_t
	{
		Debug = 0,	///< Details for the developer; hidden in Release by default.
		Info,		///< Normal events worth knowing.
		Warn,		///< Something unexpected, but the program goes on.
		Error,		///< Something failed.
		Critical	///< The program cannot go on (a failed assert).
	};

	/// The level as shown in the log: "DEBUG", "INFO", "WARNING"...
	constexpr std::string_view toString(Level level)
	{
		switch (level)
		{
		case Level::Debug:    return "DEBUG";
		case Level::Info:     return "INFO";
		case Level::Warn:     return "WARNING";
		case Level::Error:    return "ERROR";
		case Level::Critical: return "CRITICAL";
		}
		return "UNKNOWN";
	}
}
