#pragma once

/// @file
/// The engine's logger and the LATTICE_LOG_* macros (ADR-0004).

#include <format>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "LatticeSingleton.h"
#include "Logging/Sink/Sink.h"
#include "Logging/Level.h"
#include "Logging/Category.h"

namespace lattice::logging {
	/// The engine's logger: sends each message to every sink, with a timestamp.
	///
	/// Thread-safe. Messages below the minimum level are dropped (Debug and above in Debug
	/// builds, Info and above in Release). Consecutive identical messages (same level, category
	/// and text) are collapsed into a single "[repeated N times]" line.
	///
	/// Starts with one ConsoleSink. Code usually goes through the LATTICE_LOG_* macros.
	class Logger : public Singleton<Logger>
	{
		friend class Singleton<Logger>;
	public:
		/// Formats and logs a message, if its level is enabled.
		///
		/// ```cpp
		/// Logger::log(Level::Info, Category::Core, "x = {}", x);
		/// ```
		/// The text is only formatted when the level is enabled.
		template <typename... Args>
		static void log(Level level, Category cat, std::format_string<Args...> fmt, Args&&... args)
		{
			Logger& logger = getInstance();
			if (!logger.isEnabled(level))
				return;
			logger.write(level, cat, std::format(fmt, std::forward<Args>(args)...));
		}

		/// Logs an already formatted message through the instance (used by LATTICE_ASSERT).
		static void printMsg(Level level, Category cat, std::string_view msg);

		/// Logs an already formatted message, if its level is enabled.
		void write(Level level, Category cat, std::string_view msg);

		/// Messages below this level are dropped.
		void setMinLevel(Level level);
		/// The current minimum level.
		Level getMinLevel() const;
		/// True when a message of this level would be kept.
		bool isEnabled(Level level) const;

		/// Adds a destination; every following message is written to it too.
		void addSink(std::unique_ptr<Sink> sink);
		/// Flushes any pending repeat count, then removes every sink.
		void clearSinks();
		/// Emits the pending "[repeated N times]" line, if any, and forgets the last message.
		void flush();

	private:
		Logger();
		~Logger();

		void flushRepeatsLocked(std::string_view timestamp);
		void dispatchLocked(Level level, Category cat, std::string_view msg, std::string_view timestamp);
		static std::string getTimestamp();

		mutable std::mutex _mutex;
		Level _minLevel;
		std::vector<std::unique_ptr<Sink>> _sinks;

		// Deduplication state.
		bool _hasLast = false;
		Level _lastLevel = Level::Info;
		Category _lastCategory = Category::Core;
		std::string _lastMessage;
		int _repeatCount = 0;
	};
}

namespace lattice {
	/// Short name for code outside the logging module: lattice::Logger.
	using Logger = logging::Logger;
}

/// @name Logging macros
/// Log a formatted message: `LATTICE_LOG_INFO(Core, "Window {}x{}", width, height);`.
/// The category is a bare name (`Core`, `Math`...), the rest goes to std::format.
/// @{

/// Logs at Debug level: details for the programmer.
#define LATTICE_LOG_DEBUG(cat, ...)    ::lattice::Logger::log(::lattice::logging::Level::Debug,    ::lattice::logging::Category::cat, __VA_ARGS__)
/// Logs at Info level: normal events worth a line.
#define LATTICE_LOG_INFO(cat, ...)     ::lattice::Logger::log(::lattice::logging::Level::Info,     ::lattice::logging::Category::cat, __VA_ARGS__)
/// Logs at Warn level: something odd, the program goes on.
#define LATTICE_LOG_WARN(cat, ...)     ::lattice::Logger::log(::lattice::logging::Level::Warn,     ::lattice::logging::Category::cat, __VA_ARGS__)
/// Logs at Error level: something failed.
#define LATTICE_LOG_ERROR(cat, ...)    ::lattice::Logger::log(::lattice::logging::Level::Error,    ::lattice::logging::Category::cat, __VA_ARGS__)
/// Logs at Critical level: the program cannot go on.
#define LATTICE_LOG_CRITICAL(cat, ...) ::lattice::Logger::log(::lattice::logging::Level::Critical, ::lattice::logging::Category::cat, __VA_ARGS__)
/// @}
