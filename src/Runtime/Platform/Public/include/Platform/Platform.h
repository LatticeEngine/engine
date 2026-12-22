#pragma once

/// @file
/// Free functions of the platform layer: the event pump, key names (ADR-0013, section 4) and the
/// executable's folder (ADR-0017).

#include <filesystem>
#include <string>
#include <vector>

#include "Platform/Event.h"

namespace lattice::platform {

	/// Empties the system message queue and returns the events since the previous call
	/// (ADR-0013, section 4). Never blocks. The list stays valid until the next call, which
	/// clears it.
	const std::vector<Event>& pumpEvents();

	/// The name of a key in the current keyboard layout, UTF-8: Key::W gives "Z" on AZERTY.
	/// Empty for Key::Unknown. For showing keys to the player ("press Z").
	[[nodiscard]] std::string keyName(Key key);

	/// The folder of the running executable: where its data files sit, such as the compiled
	/// shaders (ADR-0017, section 4). Independent of the current directory, so it holds however
	/// the program was started. Empty if the system cannot tell.
	[[nodiscard]] std::filesystem::path executableDirectory();

}