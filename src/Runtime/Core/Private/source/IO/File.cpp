#include "IO/File.h"

#include <cstdint>
#include <fstream>
#include <system_error>

namespace lattice::io {
	std::optional<std::vector<std::byte>> readFile(const std::filesystem::path& path)
	{
		std::error_code error;
		const std::uintmax_t size = std::filesystem::file_size(path, error);
		if (error)
			return std::nullopt;

		std::vector<std::byte> bytes(static_cast<std::size_t>(size));
		std::ifstream file(path, std::ios::binary);
		if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
			return std::nullopt;
		return bytes;
	}

	bool replaceFile(const std::filesystem::path& path, std::span<const std::byte> bytes)
	{
		std::filesystem::path temporary = path;
		temporary += ".tmp";

		std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
		file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		file.close(); // a full disk can only be seen here

		std::error_code error;
		if (!file.fail())
		{
			std::filesystem::rename(temporary, path, error);
			if (!error)
				return true;
		}
		std::filesystem::remove(temporary, error);
		return false;
	}

	std::string toText(const std::filesystem::path& path)
	{
		const std::u8string text = path.generic_u8string();
		return { text.begin(), text.end() };
	}
}
