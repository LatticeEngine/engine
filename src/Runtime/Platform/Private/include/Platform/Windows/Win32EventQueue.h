#pragma once

#include <vector>
#include "Platform/Event.h"

namespace lattice::platform::win32 {
	std::vector<Event>& eventQueue();
	/// The next pumpEvents() adds its events after the ones that are already in the queue, instead of forgetting them: they arrived while
	/// something else than pumpEvents() read the messages of Windows.
	void keepEvents() noexcept;
	/// Whether keepEvents() was called since the last time this one was.
	[[nodiscard]] bool takeKeepEvents() noexcept;
}
