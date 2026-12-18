#pragma once

#include <vector>
#include "Platform/Event.h"

namespace lattice::platform::win32 {
    std::vector<Event>& eventQueue();
}