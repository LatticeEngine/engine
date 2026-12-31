#pragma once

/// @file
/// ScrollBar: which part of something too high is seen (ADR-0029, section 7).

#include "Math/Color.h"
#include "Math/Vector.h"
#include "UI/Widget.h"

namespace lattice::ui {
	/// How a ScrollBar looks. The colours are as for DrawList::addRect.
	struct ScrollBarStyle {
		math::Vec4 track{ math::srgbToLinear(math::Vec4(1.0f, 1.0f, 1.0f, 0.04f)) };	///< behind the thumb
		math::Vec4 thumb{ math::srgbToLinear(math::Vec4(1.0f, 1.0f, 1.0f, 0.20f)) };
		math::Vec4 active{ math::srgbToLinear(math::Vec4(1.0f, 1.0f, 1.0f, 0.38f)) };	///< the thumb, when the mouse is over the bar or holds it
		float width{ 12.0f };	///< in pixels
	};

	/// A vertical bar with a thumb to drag. A click beside the thumb brings it there.
	///
	/// It moves nothing by itself: the one that owns it reads offset() and draws the right part.
	///
	/// ```cpp
	/// bar.setRange(10'000.0f, 300.0f);	// 10,000 pixels, of which 300 are seen
	/// drawFrom(bar.offset());				// from 0 to 9,700
	/// ```
	class ScrollBar : public Widget {
	public:
		explicit ScrollBar(const ScrollBarStyle& style = {}) noexcept : _style(style) {}

		/// Says how high everything is, and how high the part that is seen, in pixels. offset() stays, unless it is now too far.
		void setRange(float content, float page) noexcept;
		/// Goes there, or as close as it can.
		void scrollTo(float offset) noexcept;

		/// How many pixels are above the part that is seen.
		[[nodiscard]] float offset() const noexcept { return _offset; }
		/// The largest offset(), which shows the end. 0 if everything can be seen.
		[[nodiscard]] float last() const noexcept;
		/// Where the thumb is, in pixels of the window. Empty if everything can be seen.
		[[nodiscard]] Rect thumb() const noexcept;

	protected:
		math::Vec2 onMeasure() override;
		void onDraw(const Canvas& canvas) override;
		bool onMousePressed(platform::MouseButton button, const math::Vec2& position) override;
		void onMouseDragged(const math::Vec2& position) override;

	private:
		ScrollBarStyle _style;
		float _content{ 0.0f };
		float _page{ 0.0f };
		float _offset{ 0.0f };
		float _grab{ 0.0f };	// from the top of the thumb to the mouse, while it is dragged
	};
}
