#pragma once

/// @file
/// The last messages of the log, kept in memory to be shown (ADR-0029, section 11).

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "Logging/Category.h"
#include "Logging/Level.h"

namespace lattice::logging
{
	/// One message of the log.
	struct LogEntry
	{
		Level level{ Level::Info };
		Category category{ Category::Core };
		std::string message;
		std::string timestamp;	///< as given to Sink::write
	};

	/// The last messages of the log. When it is full, a new message takes the place of the oldest.
	///
	/// Thread-safe: any thread can add messages while another one reads them. A reader gets copies, so that it can
	/// take its time without blocking the others.
	///
	/// ```cpp
	/// std::uint64_t position = 0;							// kept by the reader
	/// position = history.copySince(position, entries);	// each frame: only what is new
	/// ```
	class LogHistory {
	public:
		/// @param capacity How many messages are kept.
		/// @pre capacity is above 0.
		explicit LogHistory(std::size_t capacity = 10'000);

		/// How many messages are kept.
		[[nodiscard]] std::size_t capacity() const noexcept { return _capacity; }

		/// Adds a message, and forgets the oldest one if there are too many.
		void add(LogEntry entry);

		/// Adds to the end of out the messages that came after position, the oldest first. Those already forgotten are
		/// skipped.
		/// @param position 0 the first time, then what the previous call returned.
		/// @return The position to give to the next call.
		[[nodiscard]] std::uint64_t copySince(std::uint64_t position, std::vector<LogEntry>& out) const;

	private:
		const std::size_t _capacity;
		mutable std::mutex _mutex;		// guards everything below
		std::deque<LogEntry> _entries;	// the oldest first
		std::uint64_t _added = 0;		// since the start, forgotten ones included
	};
}
