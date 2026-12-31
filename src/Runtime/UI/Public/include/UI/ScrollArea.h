#pragma once

/// @file
/// ScrollArea: widgets that can be higher than their place (ADR-0029, section 7).

#include "UI/Widget.h"

namespace lattice::ui {
	class ScrollBar;

	/// Shows a part of its content, with a ScrollBar on its right when there is more. The wheel moves it.
	///
	/// ```cpp
	/// auto& column = area.content().addChild<Column>();	// as many children as needed
	/// ```
	class ScrollArea : public Widget {
	public:
		ScrollArea();

		/// What moves. Add the widgets to it, not to the area.
		[[nodiscard]] Widget& content() noexcept { return *_content; }
		[[nodiscard]] const ScrollBar& bar() const noexcept { return *_bar; }
		/// Back to the top.
		void scrollToTop() noexcept;

	protected:
		math::Vec2 onMeasure() override;
		void onArrange() override;
		bool onMouseWheel(float notches) override;

	private:
		// Its two children.
		Widget* _content;
		ScrollBar* _bar;
	};
}
