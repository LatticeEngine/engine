#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace lattice::tests {
	// Gives the tests a clipboard that is not the one of the user, until it is destroyed: Windows has one for each window station. Test
	// programs that run at the same time share it: one at a time.
	class PrivateClipboard {
	public:
		PrivateClipboard()
			: _mutex(CreateMutexW(nullptr, FALSE, L"LatticeTestClipboard")), _before(GetProcessWindowStation())
		{
			WaitForSingleObject(_mutex, 30'000);
			_station = CreateWindowStationW(nullptr, 0, MAXIMUM_ALLOWED, nullptr);
			_isReady = _station != nullptr && SetProcessWindowStation(_station);
		}
		~PrivateClipboard()
		{
			if (_isReady)
				SetProcessWindowStation(_before);
			if (_station != nullptr)
				CloseWindowStation(_station);
			ReleaseMutex(_mutex);
			CloseHandle(_mutex);
		}
		PrivateClipboard(const PrivateClipboard&) = delete;
		PrivateClipboard& operator=(const PrivateClipboard&) = delete;

		// false: this session cannot have one. The test must be skipped, not use the one of the user.
		[[nodiscard]] bool isReady() const { return _isReady; }

	private:
		HANDLE _mutex;
		HWINSTA _before;
		HWINSTA _station = nullptr;
		bool _isReady = false;
	};
}
