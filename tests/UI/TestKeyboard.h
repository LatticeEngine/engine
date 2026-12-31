#pragma once

#include <cstddef>
#include <string_view>

#include "Platform/Event.h"
#include "Platform/Key.h"
#include "Platform/Platform.h"
#include "UI/Interface.h"

namespace lattice::tests {
	// The key that prints letter on the keyboard of this machine: not the same place on QWERTY and on AZERTY.
	inline platform::Key keyPrinting(std::string_view letter)
	{
		for (std::size_t i = 1; i < platform::keyCount; ++i)
			if (platform::keyName(static_cast<platform::Key>(i)) == letter)
				return static_cast<platform::Key>(i);
		return platform::Key::Unknown;
	}

	// Ctrl and this letter. Whether a widget took it.
	inline bool pressWithControl(ui::Interface& interface, std::string_view letter)
	{
		interface.handle(platform::KeyPressed{ platform::Key::LeftControl });
		const bool taken = interface.handle(platform::KeyPressed{ keyPrinting(letter) });
		interface.handle(platform::KeyReleased{ platform::Key::LeftControl });
		return taken;
	}
}
