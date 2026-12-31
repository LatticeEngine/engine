#include "Platform/Platform.h"
#include "Platform/Windows/Win32Text.h"

#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace lattice::platform {
	namespace {
		// The clipboard belongs to one program at a time: opened here, given back at the end of the scope.
		class OpenedClipboard {
		public:
			OpenedClipboard() noexcept
			{
				// Another program can have it for a moment, such as a history of the clipboard: a few more tries.
				constexpr int kTries = 5;
				for (int i = 0; i < kTries && !_isOpen; ++i) {
					if (i > 0)
						Sleep(2);
					_isOpen = OpenClipboard(GetActiveWindow()) != 0;
				}
			}
			~OpenedClipboard()
			{
				if (_isOpen)
					CloseClipboard();
			}
			OpenedClipboard(const OpenedClipboard&) = delete;
			OpenedClipboard& operator=(const OpenedClipboard&) = delete;

			[[nodiscard]] bool isOpen() const noexcept { return _isOpen; }

		private:
			bool _isOpen = false;
		};
	}

	bool setClipboardText(std::string_view text)
	{
		// Windows ends a line with \r\n: some programs show a single line otherwise.
		std::string lines;
		lines.reserve(text.size());
		for (const char character : text) {
			if (character == '\n')
				lines += '\r';
			lines += character;
		}
		const std::wstring wide = win32::toWide(lines);

		// Windows wants memory that it can keep, with the final zero.
		const std::size_t size = (wide.size() + 1) * sizeof(wchar_t);
		const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
		if (memory == nullptr)
			return false;
		if (void* const bytes = GlobalLock(memory)) {
			std::memcpy(bytes, wide.c_str(), size);
			GlobalUnlock(memory);

			const OpenedClipboard clipboard;
			if (clipboard.isOpen() && EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory) != nullptr)
				return true;	// the memory now belongs to Windows
		}
		GlobalFree(memory);
		return false;
	}

	std::string clipboardText()
	{
		const OpenedClipboard clipboard;
		if (!clipboard.isOpen())
			return {};
		const HANDLE memory = GetClipboardData(CF_UNICODETEXT);
		if (memory == nullptr)
			return {};	// not a text
		const auto* const wide = static_cast<const wchar_t*>(GlobalLock(memory));
		if (wide == nullptr)
			return {};

		// Another program wrote it: the final zero may be missing.
		const std::size_t capacity = GlobalSize(memory) / sizeof(wchar_t);
		std::string text = win32::toUtf8({ wide, wcsnlen(wide, capacity) });
		GlobalUnlock(memory);
		std::erase(text, '\r');
		return text;
	}
}
