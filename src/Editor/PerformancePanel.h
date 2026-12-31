#pragma once

/// @file
/// PerformancePanel: how long the frames take, and what they draw (ADR-0029, section 8).

#include <array>
#include <cstddef>

#include "UI/Widget.h"

namespace lattice::renderer {
	struct RenderStats;
}

namespace lattice::ui {
	class Font;
	class Text;
}

namespace lattice::editor {
	/// The time from one frame to the next, as numbers and as bars, and RenderStats.
	///
	/// This time has the wait for the screen in it: 16.7 ms at 60 Hz, even if the machine could do better.
	class PerformancePanel final : public ui::Widget {
	public:
		explicit PerformancePanel(const ui::Font& font);

		/// Once per frame.
		/// @param deltaTime in seconds.
		/// @param pageCount how many shadow pages the pool has.
		void update(float deltaTime, const renderer::RenderStats& stats, std::size_t pageCount);

		/// Of the last times that were shown, in milliseconds.
		[[nodiscard]] float average() const noexcept { return _average; }
		[[nodiscard]] float longest() const noexcept { return _longest; }

	private:
		class Bars;

		// Several times per second: numbers that change at each frame cannot be read.
		static constexpr float kPeriod = 0.25f;

		// These belong to the widget.
		ui::Text* _times;
		ui::Text* _drawn;
		ui::Text* _shadows;
		Bars* _bars;
		float _elapsed{ 0.0f };
		float _slowest{ 0.0f };
		std::size_t _frames{ 0 };
		float _average{ 0.0f };
		float _longest{ 0.0f };
	};
}
