#include "Logging/Sink/FileSink.h"

namespace lattice::logging
{
	FileSink::FileSink(const std::filesystem::path& path) : _file(path)
	{
	}

	bool FileSink::isOpen() const noexcept
	{
		return _file.is_open();
	}

	void FileSink::write(Level level, Category category, std::string_view msg, std::string_view timestamp)
	{
		_file << timestamp << " - [" << toString(level) << "] - [" << toString(category) << "] - " << msg << '\n';

		if (level >= Level::Warn)
			_file.flush();
	}
}
