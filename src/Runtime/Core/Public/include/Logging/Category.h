#pragma once

/// @file
/// The engine system a log message comes from (ADR-0004).

#include <cstdint>
#include <string_view>

namespace lattice::logging {
	/// The engine system a log message comes from; shown in every log line.
	enum class Category : std::uint8_t
	{
		Core = 0,
		Math,
		Renderer,
		Audio,
		Physics,
		Asset
	};

	/// The category as shown in the log: "CORE", "MATH"...
	constexpr std::string_view toString(Category category)
	{
		switch (category)
		{
		case Category::Core:     return "CORE";
		case Category::Math:     return "MATH";
		case Category::Renderer: return "RENDERER";
		case Category::Audio:    return "AUDIO";
		case Category::Physics:  return "PHYSICS";
		case Category::Asset:    return "ASSET";
		}
		return "UNKNOWN";
	}
}
