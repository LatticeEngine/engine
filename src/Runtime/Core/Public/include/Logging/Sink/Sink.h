#pragma once

/// @file
/// The interface of a log destination (ADR-0004).

#include <string_view>

#include "Logging/Level.h"
#include "Logging/Category.h"

namespace lattice::logging {
	/// A destination for log messages: the console, a file, an in-game console...
	///
	/// The Logger serialises calls to write(), so a sink does not need its own locking.
	class Sink {
	public:
		virtual ~Sink() = default;
		/// Writes one message.
		/// @param level Severity of the message.
		/// @param category Subsystem that logged it.
		/// @param msg The formatted message.
		/// @param timestamp Local time of the message, "YYYY-MM-DD HH:MM:SS".
		virtual void write(Level level, Category category, std::string_view msg, std::string_view timestamp) = 0;
	};
}
