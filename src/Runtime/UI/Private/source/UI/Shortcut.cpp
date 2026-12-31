#include "UI/Shortcut.h"

#include "Platform/Platform.h"

namespace lattice::ui {
	bool isShortcut(platform::Key key, const Modifiers& modifiers, std::string_view letter)
	{
		return modifiers.control && platform::keyName(key) == letter;
	}
}
