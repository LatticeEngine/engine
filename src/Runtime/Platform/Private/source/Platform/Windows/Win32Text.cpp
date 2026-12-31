#include "Platform/Windows/Win32Text.h"

#include <cstddef>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace lattice::platform::win32 {
	std::wstring toWide(std::string_view utf8)
	{
		if (utf8.empty())
			return {};

		// First call without a buffer: the number of UTF-16 units it will write.
		const int length = static_cast<int>(utf8.size());
		const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), length, nullptr, 0);

		// Second call: the conversion itself, into a string of that size.
		std::wstring wide(static_cast<std::size_t>(size), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, utf8.data(), length, wide.data(), size);
		return wide;
	}

	std::string toUtf8(std::wstring_view wide)
	{
		if (wide.empty())
			return {};

		// The same two calls, the other way round.
		const int length = static_cast<int>(wide.size());
		const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), length, nullptr, 0, nullptr, nullptr);
		std::string utf8(static_cast<std::size_t>(size), '\0');
		WideCharToMultiByte(CP_UTF8, 0, wide.data(), length, utf8.data(), size, nullptr, nullptr);
		return utf8;
	}
}
