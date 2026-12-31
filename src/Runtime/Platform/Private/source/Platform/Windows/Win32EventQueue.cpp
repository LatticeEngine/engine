#include "Platform/Windows/Win32EventQueue.h"

#include <utility>

namespace lattice::platform::win32 {

	namespace {
		bool isKept = false;
	}

	void keepEvents() noexcept
	{
		isKept = true;
	}

	bool takeKeepEvents() noexcept
	{
		return std::exchange(isKept, false);
	}

	std::vector<Event>& eventQueue()
	{
		// A local static, not a global: built on the first call, so never used before it exists,
		// whatever the order in which the files' globals are built.
		static std::vector<Event> queue;
		return queue;
	}

}
