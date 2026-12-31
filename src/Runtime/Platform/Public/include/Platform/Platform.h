#pragma once

/// @file
/// Free functions of the platform layer: the event pump, key names (ADR-0013, section 4) and the
/// executable's folder (ADR-0017), the folder of the user's data and the clipboard (ADR-0029).

#include <filesystem>
#include <string>
#include <string_view>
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

	/// Where program can write for the current user, even when the folder of the executable is
	/// protected (ADR-0029, section 11): %LOCALAPPDATA%\<program> on Windows. The folder may not exist
	/// yet. Empty if the system cannot tell.
	/// @param program The name of the program, in ASCII.
	[[nodiscard]] std::filesystem::path userDataDirectory(std::string_view program);

	/// Puts a text in the clipboard, in place of what is there, for any program to paste.
	/// @param text UTF-8. Its lines end with \n.
	/// @return false if another program is using the clipboard: it has not changed.
	bool setClipboardText(std::string_view text);

	/// The text of the clipboard, in UTF-8. Its lines end with \n. Empty if it holds something else, such as an image.
	[[nodiscard]] std::string clipboardText();

}