#pragma once

/// @file
/// The log sink that writes to a file (ADR-0029, section 11).

#include <filesystem>
#include <string_view>
#include <fstream>

#include "Logging/Sink/Sink.h"

namespace lattice::logging
{
	/// Writes log messages to a text file, one per line.
	///
	/// Line format: `timestamp - [LEVEL] - [CATEGORY] - message`, as in the console but without colour
	/// codes. Messages from Warn up are on the disk at once, so that they are there even if the
	/// program crashes right after.
	class FileSink final : public Sink {
	public:
		/// Creates the file, or empties it if it exists. Its folder must exist. isOpen() says whether it worked.
		explicit FileSink(const std::filesystem::path& path);

		/// False if the file could not be opened: write() then does nothing.
		[[nodiscard]] bool isOpen() const noexcept;

		void write(Level level, Category category, std::string_view msg, std::string_view timestamp) override;

	private:
		std::ofstream _file;
	};
}
