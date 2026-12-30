#pragma once

/// @file
/// Whole files, read and written at once.

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace lattice::io {
	/// Every byte of a file. Nothing if it cannot be read: it does not exist, it is a folder, another program holds it. An empty
	/// file is not an error. Logs nothing: the caller knows what the file was for.
	[[nodiscard]] std::optional<std::vector<std::byte>> readFile(const std::filesystem::path& path);

	/// Writes a file that may already exist, without ever leaving half of one: the bytes go to a file next to it, of the same name
	/// with ".tmp" at the end, which then takes its place. A program that stops in the middle leaves the old file as it was.
	///
	/// @return false if it could not: the old file is still there, unchanged, and the ".tmp" is removed. The folder must exist.
	///
	/// This is about a program that crashes. After a power cut, what the disk had not yet written can still be lost.
	[[nodiscard]] bool replaceFile(const std::filesystem::path& path, std::span<const std::byte> bytes);

	/// A path as the log shows it. Not path::string(), which fails on Windows if the language of the system misses one of its
	/// letters.
	[[nodiscard]] std::string toText(const std::filesystem::path& path);
}
