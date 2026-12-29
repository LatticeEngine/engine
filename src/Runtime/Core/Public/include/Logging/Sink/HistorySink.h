#pragma once

/// @file
/// The log sink that keeps the last messages in memory (ADR-0029, section 11).

#include <memory>
#include <string_view>

#include "Logging/LogHistory.h"
#include "Logging/Sink/Sink.h"

namespace lattice::logging
{
	/// Adds each message to a LogHistory, that the interface reads.
	///
	/// The Logger owns the sink; the history is shared with the one who reads it, and lives as long as one of them.
	class HistorySink final : public Sink {
	public:
		/// @pre history is not null.
		explicit HistorySink(std::shared_ptr<LogHistory> history);

		void write(Level level, Category category, std::string_view msg, std::string_view timestamp) override;

	private:
		std::shared_ptr<LogHistory> _history;
	};
}
