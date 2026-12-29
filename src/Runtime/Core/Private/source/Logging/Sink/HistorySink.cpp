#include "Logging/Sink/HistorySink.h"

#include <string>
#include <utility>

namespace lattice::logging
{
	HistorySink::HistorySink(std::shared_ptr<LogHistory> history)
		: _history(std::move(history))
	{
	}

	void HistorySink::write(Level level, Category category, std::string_view msg, std::string_view timestamp)
	{
		_history->add({ level, category, std::string(msg), std::string(timestamp) });
	}
}
