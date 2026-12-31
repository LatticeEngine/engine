#include <gtest/gtest.h>

#include <functional>
#include <optional>

#include "Math/Vector.h"
#include "Platform/Event.h"
#include "UI/Button.h"
#include "UI/Canvas.h"
#include "UI/DrawList.h"
#include "UI/Font.h"
#include "UI/GlyphAtlas.h"
#include "UI/Interface.h"
#include "UI/Stack.h"
#include "UI/TestWidgets.h"

// ADR-0029, section 7: a click is the left button that goes down on a button, then up on it. No window needed.

namespace {
	using lattice::math::Vec2;
	using lattice::math::Vec4;
	using lattice::platform::MouseButton;
	using lattice::platform::MouseButtonPressed;
	using lattice::platform::MouseButtonReleased;
	using lattice::platform::MouseMoved;
	using lattice::ui::Button;
	using lattice::ui::ButtonStyle;
	using lattice::ui::Canvas;
	using lattice::ui::Column;
	using lattice::ui::DrawList;
	using lattice::ui::Font;
	using lattice::ui::GlyphAtlas;
	using lattice::ui::Interface;

	class UiButton : public testing::Test {
	protected:
		void SetUp() override
		{
			font = Font::load(LATTICE_ROBOTO);
			ASSERT_TRUE(font.has_value());
			button = &interface.root().addChild<Column>().addChild<Button>(*font, "Sun", [this] { ++clicks; }, style);
			interface.arrange(kWindow);
			inside = Vec2(button->rect().width / 2.0f, button->rect().height / 2.0f);	// over the text
			outside = Vec2(inside.x, button->rect().height + 10.0f);
		}

		void move(const Vec2& to) { interface.handle(MouseMoved{ to.x, to.y }); }
		bool press(MouseButton which = MouseButton::Left) { return interface.handle(MouseButtonPressed{ which }); }
		bool release(MouseButton which = MouseButton::Left) { return interface.handle(MouseButtonReleased{ which }); }

		void expectColor(const Vec4& expected)
		{
			DrawList list;
			list.begin(kWindow);
			interface.draw({ list, atlas });
			ASSERT_FALSE(list.vertices().empty());
			lattice::tests::expectRect(lattice::tests::drawnRect(list, 0), button->rect());
			EXPECT_EQ(list.vertices().size(), 4u * 4u);	// its rectangle, then three letters
			EXPECT_FLOAT_EQ(list.vertices()[0].color.x, expected.x);
			EXPECT_FLOAT_EQ(list.vertices()[0].color.y, expected.y);
			EXPECT_FLOAT_EQ(list.vertices()[0].color.z, expected.z);
		}

		static constexpr Vec2 kWindow{ 200.0f, 200.0f };
		ButtonStyle style{ .color = { 1.0f, 0.0f, 0.0f, 1.0f }, .hovered = { 0.0f, 1.0f, 0.0f, 1.0f }, .pressed = { 0.0f, 0.0f, 1.0f, 1.0f } };
		std::optional<Font> font;
		GlyphAtlas atlas{ 256 };
		Interface interface;
		Button* button = nullptr;
		Vec2 inside;
		Vec2 outside;
		int clicks = 0;
	};
}

TEST_F(UiButton, WouldLikeRoomForItsTextAndItsPadding)
{
	const float padding = 2.0f * style.padding;
	lattice::tests::expectSize(button->desiredSize(), font->width("Sun", style.text.size) + padding, font->lineHeight(style.text.size) + padding);
	EXPECT_EQ(button->text(), "Sun");
	button->setText("Sun: off");
	interface.arrange(kWindow);
	EXPECT_FLOAT_EQ(button->desiredSize().x, font->width("Sun: off", style.text.size) + padding);
}

TEST_F(UiButton, IsClickedWhenTheButtonGoesUp)
{
	move(inside);
	EXPECT_TRUE(press());
	EXPECT_EQ(clicks, 0);
	EXPECT_TRUE(release());
	EXPECT_EQ(clicks, 1);
	press();
	release();
	EXPECT_EQ(clicks, 2);
}

TEST_F(UiButton, MovingAwayChangesOnesMind)
{
	move(inside);
	press();
	move(outside);
	EXPECT_TRUE(release());
	EXPECT_EQ(clicks, 0);
}

TEST_F(UiButton, ComingBackBeforeLettingGoIsAClick)
{
	move(inside);
	press();
	move(outside);
	move(inside);
	release();
	EXPECT_EQ(clicks, 1);
}

TEST_F(UiButton, ArrivingWithTheButtonDownIsNotAClick)
{
	move(outside);
	EXPECT_FALSE(press());
	move(inside);
	EXPECT_FALSE(release());
	EXPECT_EQ(clicks, 0);
}

TEST_F(UiButton, OnlyTheLeftButtonClicks)
{
	move(inside);
	EXPECT_FALSE(press(MouseButton::Right));
	EXPECT_FALSE(release(MouseButton::Right));
	EXPECT_EQ(clicks, 0);
}

TEST_F(UiButton, ItsColorTellsWhatTheMouseDoes)
{
	expectColor(style.color);
	move(inside);
	expectColor(style.hovered);
	press();
	expectColor(style.pressed);
	move(outside);
	expectColor(style.color);	// letting go there would do nothing
	move(inside);
	release();
	expectColor(style.hovered);
}

TEST_F(UiButton, CanDoNothing)
{
	Interface other;
	other.root().addChild<Button>(*font, "Sun", std::function<void()>());
	other.arrange(kWindow);
	other.handle(MouseMoved{ 5.0f, 5.0f });
	EXPECT_TRUE(other.handle(MouseButtonPressed{ MouseButton::Left }));
	EXPECT_TRUE(other.handle(MouseButtonReleased{ MouseButton::Left }));
}
