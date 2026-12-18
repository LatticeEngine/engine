#include "Platform/Platform.h"
#include "Platform/Windows/Win32EventQueue.h"
#include "Platform/Windows/Win32Input.h"

#include <cstdint>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace lattice::platform {

	const std::vector<Event>& pumpEvents()
	{
		// Last frame's events are read: start a new list.
		std::vector<Event>& queue = win32::eventQueue();
		queue.clear();

		// Every message waiting for this thread's windows. PeekMessageW returns at once when
		// there are none (GetMessageW would wait: the game would freeze).
		MSG msg{};
		while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
			TranslateMessage(&msg);		// key messages -> WM_CHAR (text input)
			DispatchMessageW(&msg);		// -> windowProc -> handleMessage -> eventQueue()
		}
		return queue;
	}

	std::string keyName(Key key)
	{
		if (key == Key::Unknown)
			return {};

		// Find the key's scan code: the reverse of keyFromScanCode, by trying them all.
		// 512 tries, for a function called when a menu is shown, not every frame.
		for (std::uint16_t scanCode = 0; scanCode <= 0xFF; ++scanCode) {
			for (const bool extended : { false, true }) {
				if (win32::keyFromScanCode(scanCode, extended) != key)
					continue;

				// GetKeyNameTextW wants the lParam of WM_KEYDOWN: scan code in bits 16-23,
				// extended flag in bit 24. It answers in the current layout ("Z" on AZERTY).
				const LONG lParam = (static_cast<LONG>(scanCode) << 16) | (extended ? (1L << 24) : 0L);
				wchar_t name[64]{};
				const int length = GetKeyNameTextW(lParam, name, 64);
				if (length <= 0)
					return {};

				// UTF-16 to UTF-8: toWide the other way round.
				const int size = WideCharToMultiByte(CP_UTF8, 0, name, length, nullptr, 0, nullptr, nullptr);
				std::string utf8(static_cast<std::size_t>(size), '\0');
				WideCharToMultiByte(CP_UTF8, 0, name, length, utf8.data(), size, nullptr, nullptr);
				return utf8;
			}
		}
		return {};
	}

}