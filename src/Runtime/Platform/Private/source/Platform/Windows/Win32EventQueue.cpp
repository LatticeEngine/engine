#include "Platform/Windows/Win32EventQueue.h"

namespace lattice::platform::win32 {

	std::vector<Event>& eventQueue()
	{
		// A local static, not a global: built on the first call, so never used before it exists,
		// whatever the order in which the files' globals are built.
		static std::vector<Event> queue;
		return queue;
	}

}
