#pragma once

#include <gtest/gtest.h>

#include <cstddef>

#include "Math/Vector.h"
#include "UI/DrawList.h"
#include "UI/Rect.h"
#include "UI/Widget.h"

namespace lattice::tests {
	// The rectangle number index of a list, a letter or not: 4 corners each, the first at the top left, the third at the bottom right.
	inline ui::Rect drawnRect(const ui::DrawList& list, std::size_t index)
	{
		const math::Vec2 from = list.vertices().at(index * 4).position;
		const math::Vec2 to = list.vertices().at(index * 4 + 2).position;
		return { from.x, from.y, to.x - from.x, to.y - from.y };
	}

	// A widget that wants a given size, and counts what it is asked.
	class FixedWidget : public ui::Widget {
	public:
		FixedWidget(float width, float height) : wanted(width, height) {}

		math::Vec2 wanted;
		int measured = 0;
		int arranged = 0;
		ui::Rect seen;	// rect(), as onArrange found it

	protected:
		math::Vec2 onMeasure() override
		{
			++measured;
			return wanted;
		}
		void onArrange() override
		{
			++arranged;
			seen = rect();
		}
	};

	inline void expectSize(const math::Vec2& actual, float width, float height)
	{
		EXPECT_FLOAT_EQ(actual.x, width);
		EXPECT_FLOAT_EQ(actual.y, height);
	}

	inline void expectRect(const ui::Rect& actual, const ui::Rect& expected)
	{
		EXPECT_FLOAT_EQ(actual.x, expected.x);
		EXPECT_FLOAT_EQ(actual.y, expected.y);
		EXPECT_FLOAT_EQ(actual.width, expected.width);
		EXPECT_FLOAT_EQ(actual.height, expected.height);
	}
}
