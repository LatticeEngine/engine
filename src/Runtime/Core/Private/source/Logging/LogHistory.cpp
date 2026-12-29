#include "Logging/LogHistory.h"

#include <algorithm>
#include <utility>

namespace lattice::logging
{
	LogHistory::LogHistory(std::size_t capacity)
		: _capacity(capacity)
	{
	}

	void LogHistory::add(LogEntry entry)
	{
		std::lock_guard lock(_mutex);

		_entries.push_back(std::move(entry));
		++_added;

		if (_entries.size() > _capacity)
			_entries.pop_front();
	}

	std::uint64_t LogHistory::copySince(std::uint64_t position, std::vector<LogEntry>& out) const
	{
		std::lock_guard lock(_mutex);

		// Messages are numbered from 0 in the order they came: _entries holds the numbers from oldest to _added - 1.
		const std::uint64_t oldest = _added - _entries.size();
		const std::uint64_t first = std::max(position, oldest);

		for (std::size_t i = static_cast<std::size_t>(first - oldest); i < _entries.size(); ++i)
			out.push_back(_entries[i]);

		return _added;
	}
}
