#include <gtest/gtest.h>

#include "Math/Vector.h"
#include "UI/Canvas.h"
#include "UI/DrawList.h"
#include "UI/GlyphAtlas.h"
#include "UI/Panel.h"
#include "UI/Stack.h"
#include "UI/TestWidgets.h"

// ADR-0029, section 7: widgets draw from the back to the front, a parent then its children. No GPU needed.

namespace {
	using lattice::math::Vec2;
	using lattice::math::Vec4;
	using lattice::tests::drawnRect;
	using lattice::tests::expectRect;
	using lattice::tests::expectSize;
	using lattice::tests::FixedWidget;
	using lattice::ui::Canvas;
	using lattice::ui::Column;
	using lattice::ui::DrawList;
	using lattice::ui::GlyphAtlas;
	using lattice::ui::Panel;
	using lattice::ui::StackSpace;
	using lattice::ui::Widget;

	const Vec4 kRed(1.0f, 0.0f, 0.0f, 1.0f);
	const Vec4 kGreen(0.0f, 1.0f, 0.0f, 1.0f);
	const Vec4 kBlue(0.0f, 0.0f, 1.0f, 1.0f);

	class UiPanel : public testing::Test {
	protected:
		void SetUp() override { list.begin(Vec2(800.0f, 600.0f)); }

		void drawIn(Widget& root, const lattice::ui::Rect& place)
		{
			root.measure();
			root.arrange(place);
			root.draw(canvas);
		}
		// The number of rectangles drawn.
		[[nodiscard]] std::size_t count() const { return list.vertices().size() / 4; }
		void expectColor(std::size_t index, const Vec4& expected) const
		{
			const Vec4 color = list.vertices().at(index * 4).color;
			EXPECT_FLOAT_EQ(color.x, expected.x);
			EXPECT_FLOAT_EQ(color.y, expected.y);
			EXPECT_FLOAT_EQ(color.z, expected.z);
		}

		DrawList list;
		GlyphAtlas atlas{ 64 };
		Canvas canvas{ list, atlas };
	};
}

TEST_F(UiPanel, AWidgetAloneDrawsNothing)
{
	Widget root;
	drawIn(root, { 0.0f, 0.0f, 100.0f, 100.0f });
	EXPECT_EQ(count(), 0u);
}

TEST_F(UiPanel, FillsItsPlaceWithItsColor)
{
	Panel panel(kRed);
	drawIn(panel, { 10.0f, 20.0f, 300.0f, 200.0f });
	ASSERT_EQ(count(), 1u);
	expectRect(drawnRect(list, 0), { 10.0f, 20.0f, 300.0f, 200.0f });
	expectColor(0, kRed);
}

TEST_F(UiPanel, TheColorCanChange)
{
	Panel panel(kRed);
	panel.setColor(kGreen);
	drawIn(panel, { 0.0f, 0.0f, 10.0f, 10.0f });
	ASSERT_EQ(count(), 1u);
	expectColor(0, kGreen);
}

TEST_F(UiPanel, WouldLikeTheSizeOfItsChild)
{
	Panel panel(kRed);
	panel.addChild<FixedWidget>(70.0f, 30.0f);
	expectSize(panel.measure(), 70.0f, 30.0f);
}

// The last one drawn is on top: a parent, its first child with all that is below it, then the second child.
TEST_F(UiPanel, AParentIsDrawnBeforeItsChildren)
{
	Panel root(kRed);
	root.addChild<Panel>(kGreen).addChild<Panel>(kBlue);
	root.addChild<Panel>(kRed);
	drawIn(root, { 0.0f, 0.0f, 10.0f, 10.0f });
	ASSERT_EQ(count(), 4u);
	expectColor(0, kRed);
	expectColor(1, kGreen);
	expectColor(2, kBlue);
	expectColor(3, kRed);
}

// A widget that draws nothing still draws its children, where it placed them.
TEST_F(UiPanel, ThePanelsOfAColumn)
{
	Column column(StackSpace{ .padding = 5.0f, .between = 2.0f });
	column.addChild<Panel>(kGreen).addChild<FixedWidget>(50.0f, 20.0f);
	column.addChild<Panel>(kBlue).addChild<FixedWidget>(50.0f, 30.0f);
	drawIn(column, { 0.0f, 0.0f, 100.0f, 100.0f });
	ASSERT_EQ(count(), 2u);
	expectRect(drawnRect(list, 0), { 5.0f, 5.0f, 90.0f, 20.0f });
	expectRect(drawnRect(list, 1), { 5.0f, 27.0f, 90.0f, 30.0f });
}

TEST_F(UiPanel, AHiddenOneIsNotDrawnNorItsChildren)
{
	Panel root(kRed);
	Panel& hidden = root.addChild<Panel>(kGreen);
	hidden.addChild<Panel>(kBlue);
	hidden.setVisible(false);
	drawIn(root, { 0.0f, 0.0f, 10.0f, 10.0f });
	ASSERT_EQ(count(), 1u);
	expectColor(0, kRed);
}
