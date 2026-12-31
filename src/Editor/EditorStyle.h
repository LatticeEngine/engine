#pragma once

/// @file
/// The colours and the sizes that the panels of the editor share.

#include <filesystem>
#include <string>

#include "Math/Color.h"
#include "Math/Vector.h"
#include "UI/Button.h"
#include "UI/Text.h"
#include "UI/TextField.h"

namespace lattice::editor {
	/// A grey picked on the screen, a little blue.
	[[nodiscard]] inline math::Vec4 grey(float value)
	{
		return math::srgbToLinear(math::Vec4(value, value * 1.08f, value * 1.22f, 1.0f));
	}

	inline constexpr float kTextSize = 13.0f;

	[[nodiscard]] inline ui::TextStyle textStyle(float brightness = 0.9f)
	{
		return { .size = kTextSize, .color = math::srgbToLinear(math::Vec4(brightness, brightness, brightness, 1.0f)) };
	}

	[[nodiscard]] inline ui::ButtonStyle buttonStyle()
	{
		return { .color = grey(0.21f), .hovered = grey(0.28f), .text = textStyle(), .padding = 4.0f };
	}

	[[nodiscard]] inline ui::TextFieldStyle fieldStyle()
	{
		return { .text = textStyle(), .padding = 4.0f, .width = 40.0f };
	}

	/// In UTF-8, for the interface and the log.
	[[nodiscard]] inline std::string textOf(const std::filesystem::path& path)
	{
		const std::u8string text = path.generic_u8string();
		return std::string(text.begin(), text.end());
	}

	/// The other way.
	[[nodiscard]] inline std::filesystem::path pathOf(const std::string& text)
	{
		return std::filesystem::path(std::u8string(text.begin(), text.end()));
	}
}
