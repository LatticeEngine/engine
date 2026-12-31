#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Platform/Event.h"
#include "UI/CheckBox.h"
#include "UI/Dialog.h"
#include "UI/DrawList.h"
#include "UI/Font.h"
#include "UI/GlyphAtlas.h"
#include "UI/Interface.h"
#include "UI/Menu.h"
#include "UI/NumberField.h"
#include "UI/ScrollArea.h"
#include "UI/ScrollBar.h"
#include "UI/Stack.h"
#include "UI/TestWidgets.h"
#include "UI/TextField.h"

// ADR-0029, step 11: the widgets of the Inspector. No window needed.

namespace {
	using lattice::platform::Key;
	using lattice::platform::KeyPressed;
	using lattice::platform::MouseButton;
	using lattice::platform::MouseButtonPressed;
	using lattice::platform::MouseButtonReleased;
	using lattice::platform::MouseMoved;
	using lattice::platform::MouseWheel;
	using lattice::platform::TextInput;
	using lattice::tests::expectRect;
	using lattice::tests::FixedWidget;
	using lattice::ui::CheckBox;
	using lattice::ui::Column;
	using lattice::ui::Font;
	using lattice::ui::Interface;
	using lattice::ui::Menu;
	using lattice::ui::NumberField;
	using lattice::ui::ScrollArea;
	using lattice::ui::TextField;

	class UiEditing : public testing::Test {
	protected:
		void SetUp() override
		{
			font = Font::load(LATTICE_ROBOTO);
			ASSERT_TRUE(font.has_value());
			column = &interface.root().addChild<Column>();
		}
		void arrange() { interface.arrange({ 200.0f, 200.0f }); }
		void press(float x, float y)
		{
			interface.handle(MouseMoved{ x, y });
			interface.handle(MouseButtonPressed{ MouseButton::Left });
		}
		void release(float x, float y)
		{
			interface.handle(MouseMoved{ x, y });
			interface.handle(MouseButtonReleased{ MouseButton::Left });
		}
		void click(float x, float y)
		{
			press(x, y);
			release(x, y);
		}
		void type(std::u32string_view text)
		{
			for (const char32_t character : text)
				interface.handle(TextInput{ character });
		}
		void key(Key pressed) { interface.handle(KeyPressed{ pressed }); }

		std::optional<Font> font;
		Interface interface;
		Column* column = nullptr;
	};

	using Numbers = std::vector<std::pair<double, bool>>;
}

TEST_F(UiEditing, ACheckBoxChangesAtEachClick)
{
	std::vector<bool> changes;
	auto& box = column->addChild<CheckBox>(false, [&](bool on) { changes.push_back(on); });
	arrange();
	click(8.0f, 8.0f);
	EXPECT_TRUE(box.isOn());
	click(8.0f, 8.0f);
	click(100.0f, 8.0f);	// beside the square
	press(8.0f, 8.0f);
	release(8.0f, 150.0f);	// let go elsewhere
	EXPECT_EQ(changes, (std::vector<bool>{ true, false }));
	box.setOn(true);
	EXPECT_EQ(changes.size(), 2u);
}

TEST_F(UiEditing, ATextIsGivenOnceTheUserIsDone)
{
	std::vector<std::string> done;
	auto& field = column->addChild<TextField>(*font, "", nullptr);
	field.setOnDone([&](const std::string& text) { done.push_back(text); });
	field.setText("a");
	arrange();
	click(150.0f, 5.0f);
	type(U"b");
	EXPECT_TRUE(done.empty());
	key(Key::Enter);
	EXPECT_EQ(done, std::vector<std::string>{ "ab" });
	type(U"c");
	click(100.0f, 190.0f);	// elsewhere
	EXPECT_EQ(done, (std::vector<std::string>{ "ab", "abc" }));
	click(150.0f, 5.0f);
	type(U"d");
	key(Key::Escape);
	EXPECT_EQ(field.text(), "abc");
	EXPECT_EQ(done.size(), 2u);
	click(150.0f, 5.0f);
	click(100.0f, 190.0f);
	EXPECT_EQ(done.size(), 2u);	// nothing changed
}

TEST_F(UiEditing, ANumberIsShownWithoutUselessZeros)
{
	EXPECT_EQ(NumberField::format(2.0), "2");
	EXPECT_EQ(NumberField::format(-0.5), "-0.5");
	EXPECT_EQ(NumberField::format(1.23456), "1.235");
	EXPECT_EQ(NumberField::format(-0.0001), "0");
	EXPECT_EQ(NumberField::format(1200.0), "1200");
}

TEST_F(UiEditing, ANumberIsDragged)
{
	Numbers changes;
	auto& field = column->addChild<NumberField>(*font, 1.0, lattice::ui::NumberRange{ .min = 0.0, .max = 1.5, .step = 0.01 },
		[&](double value, bool isDone) { changes.emplace_back(value, isDone); });
	arrange();
	press(50.0f, 5.0f);
	interface.handle(MouseMoved{ 52.0f, 5.0f });	// a hand that shakes
	EXPECT_TRUE(changes.empty());
	interface.handle(MouseMoved{ 70.0f, 5.0f });
	EXPECT_NEAR(field.value(), 1.2, 1e-6);
	field.setValue(8.0);	// ignored: the user has it
	interface.handle(MouseMoved{ 500.0f, 5.0f });
	release(500.0f, 5.0f);
	ASSERT_EQ(changes.size(), 3u);
	EXPECT_FALSE(changes[1].second);
	EXPECT_EQ(changes[2], (std::pair<double, bool>{ 1.5, true }));
	EXPECT_EQ(field.text(), "1.5");
}

TEST_F(UiEditing, ANumberIsTypedAfterAClick)
{
	Numbers changes;
	auto& field = column->addChild<NumberField>(*font, 7.0, lattice::ui::NumberRange{ .max = 100.0 }, [&](double value, bool isDone) { changes.emplace_back(value, isDone); });
	arrange();
	click(50.0f, 5.0f);
	type(U"2,5");	// replaces the 7
	EXPECT_EQ(field.text(), "2,5");
	key(Key::Enter);
	EXPECT_EQ(field.text(), "2.5");
	type(U"500");
	click(50.0f, 190.0f);
	EXPECT_EQ(changes, (Numbers{ { 2.5, true }, { 100.0, true } }));
	click(50.0f, 5.0f);
	type(U"abc");
	key(Key::Enter);
	EXPECT_EQ(field.text(), "100");	// not a number: as before
	type(U"3");
	key(Key::Escape);
	EXPECT_EQ(field.text(), "100");
	EXPECT_EQ(changes.size(), 2u);
}

TEST_F(UiEditing, AWholeNumberHasNoPoint)
{
	auto& field = column->addChild<NumberField>(*font, 1.0, lattice::ui::NumberRange{ .step = 0.1, .isWhole = true }, nullptr);
	arrange();
	press(50.0f, 5.0f);
	release(66.0f, 5.0f);
	EXPECT_EQ(field.text(), "3");	// 2.6
}

TEST_F(UiEditing, AScrollAreaMovesItsContent)
{
	auto& area = interface.root().addChild<ScrollArea>();
	auto& tall = area.content().addChild<FixedWidget>(50.0f, 500.0f);
	arrange();
	expectRect(tall.rect(), { 0.0f, 0.0f, 188.0f, 500.0f });
	interface.handle(MouseMoved{ 50.0f, 50.0f });
	EXPECT_TRUE(interface.handle(MouseWheel{ -1.0f }));
	arrange();
	EXPECT_FLOAT_EQ(tall.rect().y, -60.0f);
	interface.handle(MouseWheel{ -100.0f });
	arrange();
	EXPECT_FLOAT_EQ(tall.rect().y, -300.0f);
	tall.wanted.y = 100.0f;	// it fits now
	arrange();
	expectRect(tall.rect(), { 0.0f, 0.0f, 188.0f, 200.0f });
}

TEST_F(UiEditing, AMenuGivesTheLineThatIsClicked)
{
	auto& below = column->addChild<CheckBox>(false, nullptr);
	auto& menu = interface.root().addChild<Menu>(*font);
	arrange();
	EXPECT_FALSE(menu.isOpen());
	click(8.0f, 8.0f);
	EXPECT_TRUE(below.isOn());	// closed, it lets the clicks go through

	std::optional<std::size_t> chosen;
	menu.open({ 0.0f, 0.0f }, { "one", "two", "three" }, [&](std::size_t line) { chosen = line; });
	const lattice::ui::Rect second = menu.lineRect(1);
	click(second.x + 5.0f, second.y + 5.0f);
	EXPECT_EQ(chosen, 1u);
	EXPECT_FALSE(menu.isOpen());

	chosen.reset();
	menu.open({ 50.0f, 50.0f }, { "one" }, [&](std::size_t line) { chosen = line; });
	click(8.0f, 8.0f);	// outside: closes it, and nothing else
	EXPECT_FALSE(menu.isOpen());
	EXPECT_TRUE(below.isOn());
	EXPECT_FALSE(chosen.has_value());
}

TEST_F(UiEditing, AMenuStaysInTheWindow)
{
	auto& menu = interface.root().addChild<Menu>(*font);
	arrange();
	menu.open({ 190.0f, 190.0f }, { "one", "two" }, nullptr);
	EXPECT_LE(menu.lineRect(1).x + menu.lineRect(1).width, 200.0f);
	EXPECT_LE(menu.lineRect(1).y + menu.lineRect(1).height, 200.0f);

	std::vector<std::string> many(100, "line");
	std::size_t chosen = 0;
	menu.open({ 0.0f, 0.0f }, many, [&](std::size_t line) { chosen = line; });
	interface.handle(MouseMoved{ 20.0f, 20.0f });
	interface.handle(MouseWheel{ -1'000.0f });
	click(20.0f, 195.0f);
	EXPECT_EQ(chosen, 99u);
}

// A choice of the menu can open another one.
TEST_F(UiEditing, AMenuCanOpenItselfAgain)
{
	auto& menu = interface.root().addChild<Menu>(*font);
	arrange();
	menu.open({ 0.0f, 0.0f }, { "one" }, [&](std::size_t) { menu.open({ 0.0f, 0.0f }, { "two" }, nullptr); });
	click(20.0f, 10.0f);
	EXPECT_TRUE(menu.isOpen());
	EXPECT_EQ(menu.lines(), std::vector<std::string>{ "two" });
}

// The widgets of a list are destroyed while one has the keyboard and the mouse is over another.
TEST_F(UiEditing, WidgetsThatAreDestroyedAreForgotten)
{
	auto& list = column->addChild<Column>();
	int done = 0;
	list.addChild<TextField>(*font, "", nullptr).setOnDone([&](const std::string&) { ++done; });
	arrange();
	click(20.0f, 5.0f);
	type(U"a");
	interface.handle(MouseButtonPressed{ MouseButton::Left });
	list.removeChildren();
	EXPECT_TRUE(list.children().empty());
	EXPECT_FALSE(interface.handle(TextInput{ U'b' }));
	EXPECT_FALSE(interface.handle(MouseButtonReleased{ MouseButton::Left }));
	interface.handle(MouseMoved{ 21.0f, 5.0f });
	EXPECT_EQ(done, 0);
	list.addChild<CheckBox>(false, nullptr);
	arrange();
	EXPECT_TRUE(list.isHovered());
}

TEST(UiShapes, ATriangleIsClockwise)
{
	lattice::ui::DrawList list;
	const lattice::math::Vec4 red(1.0f, 0.0f, 0.0f, 1.0f);
	list.begin({ 100.0f, 100.0f });
	list.addTriangle({ 0.0f, 0.0f }, { 0.0f, 10.0f }, { 10.0f, 0.0f }, red);	// the other way
	ASSERT_EQ(list.indices().size(), 3u);
	const auto& a = list.vertices()[0].position;
	const auto& b = list.vertices()[1].position;
	const auto& c = list.vertices()[2].position;
	EXPECT_GT((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x), 0.0f);
	list.addTriangle({ 0.0f, 0.0f }, { 5.0f, 5.0f }, { 10.0f, 10.0f }, red);	// flat
	list.addTriangle({ 200.0f, 0.0f }, { 210.0f, 0.0f }, { 200.0f, 10.0f }, red);	// outside
	EXPECT_EQ(list.indices().size(), 3u);
}

TEST(UiShapes, ALineHasItsThickness)
{
	lattice::ui::DrawList list;
	list.begin({ 100.0f, 100.0f });
	list.addLine({ 10.0f, 50.0f }, { 60.0f, 50.0f }, 4.0f, { 1.0f, 1.0f, 1.0f, 1.0f });
	float top = 100.0f;
	float bottom = 0.0f;
	for (const lattice::ui::Vertex& vertex : list.vertices())
	{
		top = std::min(top, vertex.position.y);
		bottom = std::max(bottom, vertex.position.y);
	}
	EXPECT_FLOAT_EQ(top, 48.0f);
	EXPECT_FLOAT_EQ(bottom, 52.0f);
	const std::size_t before = list.indices().size();
	list.addLine({ 10.0f, 50.0f }, { 10.0f, 50.0f }, 4.0f, { 1.0f, 1.0f, 1.0f, 1.0f });
	EXPECT_EQ(list.indices().size(), before);
}

TEST_F(UiEditing, ADialogIsAnsweredFirst)
{
	auto& below = column->addChild<CheckBox>(false, nullptr);
	auto& dialog = interface.root().addChild<lattice::ui::Dialog>(*font);
	interface.arrange({ 400.0f, 300.0f });
	click(8.0f, 8.0f);
	EXPECT_TRUE(below.isOn());	// closed, it lets the clicks go through

	std::vector<std::size_t> given;
	const auto keep = [&](std::size_t index) { given.push_back(index); };
	dialog.ask("Save?\nReally?", { "Yes", "No", "Cancel" }, keep);
	EXPECT_EQ(dialog.lines(), (std::vector<std::string>{ "Save?", "Really?" }));
	click(8.0f, 8.0f);
	EXPECT_TRUE(below.isOn());
	EXPECT_TRUE(dialog.isOpen());
	const lattice::ui::Rect no = dialog.buttonRect(1);
	press(no.x + 5.0f, no.y + 5.0f);
	release(8.0f, 8.0f);	// changed one's mind
	EXPECT_TRUE(given.empty());
	click(no.x + 5.0f, no.y + 5.0f);
	EXPECT_EQ(given, std::vector<std::size_t>{ 1 });
	EXPECT_FALSE(dialog.isOpen());
	dialog.answer(0);	// too late
	EXPECT_EQ(given.size(), 1u);

	// An answer can ask something else.
	dialog.ask("One?", { "Yes" }, [&](std::size_t) { dialog.ask("Two?", { "Yes" }, keep); });
	dialog.answer(0);
	EXPECT_TRUE(dialog.isOpen());
	dialog.answer(0);
	EXPECT_EQ(given, (std::vector<std::size_t>{ 1, 0 }));
}
