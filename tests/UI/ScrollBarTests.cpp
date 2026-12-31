#include <gtest/gtest.h>

#include "Platform/Event.h"
#include "UI/Interface.h"
#include "UI/ScrollBar.h"
#include "UI/TestWidgets.h"

// ADR-0029, section 7: the bar that says which part is seen. No window needed.

namespace {
	using lattice::platform::MouseButton;
	using lattice::platform::MouseButtonPressed;
	using lattice::platform::MouseButtonReleased;
	using lattice::platform::MouseMoved;
	using lattice::tests::expectRect;
	using lattice::ui::Interface;
	using lattice::ui::ScrollBar;

	// 100 pixels high.
	class UiScrollBar : public testing::Test {
	protected:
		void SetUp() override
		{
			bar = &interface.root().addChild<ScrollBar>();
			interface.arrange({ 12.0f, 100.0f });
		}

		void move(float y) { interface.handle(MouseMoved{ 6.0f, y }); }
		void press(float y)
		{
			move(y);
			interface.handle(MouseButtonPressed{ MouseButton::Left });
		}

		Interface interface;
		ScrollBar* bar = nullptr;
	};
}

TEST_F(UiScrollBar, WithoutAnythingHiddenThereIsNoThumb)
{
	bar->setRange(80.0f, 100.0f);
	bar->scrollTo(50.0f);
	EXPECT_FLOAT_EQ(bar->offset(), 0.0f);
	EXPECT_FLOAT_EQ(bar->last(), 0.0f);
	EXPECT_TRUE(bar->thumb().isEmpty());
	press(50.0f);
	EXPECT_FLOAT_EQ(bar->offset(), 0.0f);
}

TEST_F(UiScrollBar, TheThumbIsAsLargeAsThePartThatIsSeen)
{
	bar->setRange(200.0f, 100.0f);
	expectRect(bar->thumb(), { 0.0f, 0.0f, 12.0f, 50.0f });
	bar->scrollTo(100.0f);
	expectRect(bar->thumb(), { 0.0f, 50.0f, 12.0f, 50.0f });
	bar->setRange(1'000'000.0f, 100.0f);
	EXPECT_GE(bar->thumb().height, 20.0f);	// it can still be caught
}

TEST_F(UiScrollBar, ItStaysInItsRange)
{
	bar->setRange(300.0f, 100.0f);
	bar->scrollTo(1'000.0f);
	EXPECT_FLOAT_EQ(bar->offset(), 200.0f);
	bar->scrollTo(-5.0f);
	EXPECT_FLOAT_EQ(bar->offset(), 0.0f);
	bar->scrollTo(200.0f);
	bar->setRange(150.0f, 100.0f);	// some of it is gone
	EXPECT_FLOAT_EQ(bar->offset(), 50.0f);
}

TEST_F(UiScrollBar, TheThumbFollowsTheMouse)
{
	bar->setRange(200.0f, 100.0f);
	press(10.0f);
	EXPECT_FLOAT_EQ(bar->offset(), 0.0f);	// it does not jump
	move(35.0f);
	EXPECT_FLOAT_EQ(bar->offset(), 50.0f);
	move(500.0f);
	EXPECT_FLOAT_EQ(bar->offset(), 100.0f);
	interface.handle(MouseButtonReleased{ MouseButton::Left });
	move(0.0f);
	EXPECT_FLOAT_EQ(bar->offset(), 100.0f);
}

TEST_F(UiScrollBar, AClickBesideTheThumbBringsItThere)
{
	bar->setRange(400.0f, 100.0f);	// a thumb of 25
	press(50.0f);
	EXPECT_FLOAT_EQ(bar->thumb().y, 37.5f);
	EXPECT_FLOAT_EQ(bar->offset(), 150.0f);
}
