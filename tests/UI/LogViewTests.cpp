#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Logging/LogHistory.h"
#include "Platform/Event.h"
#include "Platform/Platform.h"
#include "Support/PrivateClipboard.h"
#include "UI/DrawList.h"
#include "UI/Font.h"
#include "UI/GlyphAtlas.h"
#include "UI/Interface.h"
#include "UI/LogLines.h"
#include "UI/LogView.h"
#include "UI/TestKeyboard.h"

// ADR-0029, section 11: the log on the screen. No window needed.

namespace {
	using lattice::logging::Category;
	using lattice::logging::Level;
	using lattice::logging::LogHistory;
	using lattice::platform::Key;
	using lattice::platform::KeyPressed;
	using lattice::platform::MouseButton;
	using lattice::platform::MouseButtonPressed;
	using lattice::platform::MouseButtonReleased;
	using lattice::platform::MouseMoved;
	using lattice::platform::MouseWheel;
	using lattice::platform::TextInput;
	using lattice::ui::DrawList;
	using lattice::ui::Font;
	using lattice::ui::GlyphAtlas;
	using lattice::ui::Interface;
	using lattice::ui::LogFilter;
	using lattice::ui::LogLines;
	using lattice::ui::LogView;

	class UiLog : public testing::Test {
	protected:
		void SetUp() override
		{
			font = Font::load(LATTICE_ROBOTO);
			ASSERT_TRUE(font.has_value());
		}

		void add(std::string message, Level level = Level::Info, Category category = Category::Core)
		{
			history->add({ level, category, std::move(message), "2026-12-29 14:43:05.123" });
		}
		void addMany(int count)
		{
			for (int i = 0; i < count; ++i)
				add(std::format("message {}", _next++));
		}
		// A frame, in a window with room for ten lines.
		void frame() { interface.arrange({ 600.0f, kLines * lineHeight() }); }
		float lineHeight() const { return std::ceil(font->lineHeight(13.0f)); }
		void draw()
		{
			list.begin({ 600.0f, kLines * lineHeight() });
			interface.draw({ list, atlas });
		}

		void move(float line) { interface.handle(MouseMoved{ 200.0f, (line + 0.5f) * lineHeight() }); }
		// Goes down on one line of the window, and up on another.
		void select(float from, float to)
		{
			move(from);
			interface.handle(MouseButtonPressed{ MouseButton::Left });
			move(to);
			interface.handle(MouseButtonReleased{ MouseButton::Left });
		}

		static constexpr float kLines = 10.0f;
		std::optional<Font> font;
		std::shared_ptr<LogHistory> history = std::make_shared<LogHistory>(1'000);
		Interface interface;
		DrawList list;
		GlyphAtlas atlas{ 512 };
	private:
		int _next = 0;
	};

	// The lines alone, in the whole window.
	class UiLogLines : public UiLog {
	protected:
		void SetUp() override
		{
			UiLog::SetUp();
			lines = &interface.root().addChild<LogLines>(*font, history);
		}

		std::vector<std::string> shown() const
		{
			std::vector<std::string> all;
			for (std::size_t i = 0; i < lines->lineCount(); ++i)
				all.emplace_back(lines->line(i));
			return all;
		}
		// The line at the top of the window: a click selects it.
		std::string top()
		{
			select(0.0f, 0.0f);
			const std::string text = lines->selectedText();
			return text.substr(text.rfind("] - ") + 4);
		}

		LogLines* lines = nullptr;
	};
}

TEST_F(UiLogLines, EachFrameReadsWhatIsNew)
{
	frame();
	EXPECT_EQ(lines->lineCount(), 0u);
	add("one");
	EXPECT_EQ(lines->lineCount(), 0u);
	frame();
	add("two");
	frame();
	frame();
	EXPECT_EQ(shown(), (std::vector<std::string>{ "one", "two" }));
}

TEST_F(UiLogLines, AMessageWithSeveralLinesTakesAsMany)
{
	add("one\ntwo\n");
	add("");
	add("three\n\nfour");
	frame();
	EXPECT_EQ(shown(), (std::vector<std::string>{ "one", "two", "", "three", "", "four" }));
}

TEST_F(UiLogLines, TheFilterChoosesTheMessages)
{
	add("The Sky", Level::Info, Category::Renderer);
	add("a cloud", Level::Warn, Category::Renderer);
	add("in the sky\nand below", Level::Error, Category::Core);
	frame();

	LogFilter filter;
	filter.text = "SKY";
	lines->setFilter(filter);
	EXPECT_EQ(shown(), (std::vector<std::string>{ "The Sky", "in the sky", "and below" }));	// the whole message
	filter.category = Category::Renderer;
	lines->setFilter(filter);
	EXPECT_EQ(shown(), std::vector<std::string>{ "The Sky" });
	filter.text.clear();
	filter.levels[static_cast<std::size_t>(Level::Info)] = false;
	lines->setFilter(filter);
	EXPECT_EQ(shown(), std::vector<std::string>{ "a cloud" });

	add("hidden", Level::Info, Category::Renderer);	// what comes later passes the filter too
	add("rain", Level::Warn, Category::Renderer);
	frame();
	EXPECT_EQ(shown(), (std::vector<std::string>{ "a cloud", "rain" }));
	lines->setFilter({});
	EXPECT_EQ(lines->lineCount(), 6u);
}

TEST_F(UiLogLines, ItFollowsTheLastMessage)
{
	addMany(50);
	frame();
	EXPECT_TRUE(lines->isFollowing());
	EXPECT_EQ(top(), "message 40");
	addMany(5);
	frame();
	EXPECT_EQ(top(), "message 45");
}

TEST_F(UiLogLines, GoingUpStopsItAndGoingBackToTheEndStartsItAgain)
{
	addMany(50);
	frame();
	move(5.0f);
	EXPECT_TRUE(interface.handle(MouseWheel{ 2.0f }));	// three lines each
	frame();
	EXPECT_FALSE(lines->isFollowing());
	EXPECT_EQ(top(), "message 34");
	addMany(20);
	frame();
	EXPECT_EQ(top(), "message 34");

	interface.handle(MouseWheel{ -100.0f });
	frame();
	EXPECT_TRUE(lines->isFollowing());
	addMany(1);
	frame();
	EXPECT_EQ(top(), "message 61");
}

// The history only keeps 1,000 messages.
TEST_F(UiLogLines, WhatIsReadDoesNotMoveWhenTheOldestGo)
{
	addMany(1'000);
	frame();
	interface.handle(MouseMoved{ 200.0f, 5.0f });
	interface.handle(MouseWheel{ 100.0f });
	frame();
	EXPECT_EQ(top(), "message 690");
	addMany(300);
	frame();
	EXPECT_EQ(lines->lineCount(), 1'000u);
	EXPECT_EQ(lines->line(0), "message 300");
	EXPECT_EQ(top(), "message 690");
	addMany(600);	// it is gone too: the oldest one that is left
	frame();
	EXPECT_EQ(top(), "message 900");
	addMany(5'000);	// more than it keeps, in one frame
	frame();
	EXPECT_EQ(lines->line(0), "message 5900");
	EXPECT_EQ(lines->line(999), "message 6899");
}

TEST_F(UiLogLines, TheKeysMoveToo)
{
	addMany(50);
	frame();
	select(3.0f, 3.0f);
	const auto press = [this](Key key) {
		EXPECT_TRUE(interface.handle(KeyPressed{ key }));
		frame();
		return top();
	};
	EXPECT_EQ(press(Key::Up), "message 39");
	EXPECT_EQ(press(Key::PageUp), "message 29");
	EXPECT_EQ(press(Key::Home), "message 0");
	EXPECT_EQ(press(Key::Down), "message 1");
	EXPECT_EQ(press(Key::PageDown), "message 11");
	EXPECT_EQ(press(Key::End), "message 40");
	EXPECT_FALSE(interface.handle(KeyPressed{ Key::W }));	// for the game
}

TEST_F(UiLogLines, SelectedLinesAreAsInTheLogFile)
{
	add("one");
	add("two\nand more", Level::Warn, Category::Renderer);
	add("three");
	frame();
	EXPECT_EQ(lines->selectedText(), "");
	select(1.0f, 0.0f);	// upwards
	EXPECT_EQ(lines->selectedText(), "2026-12-29 14:43:05.123 - [INFO] - [CORE] - one\n2026-12-29 14:43:05.123 - [WARNING] - [RENDERER] - two");
	select(2.0f, 3.0f);
	EXPECT_EQ(lines->selectedText(), "and more\n2026-12-29 14:43:05.123 - [INFO] - [CORE] - three");
	select(8.0f, 8.0f);	// below the last one
	EXPECT_EQ(lines->selectedText(), "");
}

TEST_F(UiLogLines, ASelectionStaysOnItsLines)
{
	addMany(1'000);
	frame();
	select(0.0f, 1.0f);
	const std::string before = lines->selectedText();
	EXPECT_NE(before.find("message 990"), std::string::npos);
	addMany(500);
	frame();
	EXPECT_EQ(lines->selectedText(), before);
	addMany(491);	// the first of the two is forgotten
	frame();
	EXPECT_EQ(lines->selectedText().find("message 990"), std::string::npos);
	EXPECT_NE(lines->selectedText().find("message 991"), std::string::npos);
	addMany(500);
	frame();
	EXPECT_EQ(lines->selectedText(), "");
}

TEST_F(UiLogLines, ControlAAndControlCCopyEverything)
{
	const lattice::tests::PrivateClipboard clipboard;
	if (!clipboard.isReady())
		GTEST_SKIP() << "no private clipboard in this session";
	addMany(30);
	frame();
	select(0.0f, 0.0f);
	EXPECT_TRUE(lattice::tests::pressWithControl(interface, "A"));
	EXPECT_TRUE(lattice::tests::pressWithControl(interface, "C"));
	const std::string copied = lattice::platform::clipboardText();
	EXPECT_EQ(copied, lines->selectedText());
	EXPECT_NE(copied.find("message 0\n"), std::string::npos);
	EXPECT_NE(copied.find("message 29"), std::string::npos);
}

// Ten lines or a thousand: the same letters.
TEST_F(UiLogLines, OnlyTheLinesThatAreSeenAreDrawn)
{
	for (int i = 0; i < 11; ++i)
		add("the same");
	frame();
	draw();
	const std::size_t few = list.vertices().size();
	EXPECT_GT(few, 0u);
	for (int i = 0; i < 900; ++i)
		add("the same");
	frame();
	draw();
	EXPECT_EQ(list.vertices().size(), few);
}

TEST_F(UiLogLines, ALineHasTheColourOfItsLevel)
{
	const lattice::ui::LogStyle style;
	add("x", Level::Error);
	frame();
	draw();
	EXPECT_FLOAT_EQ(list.vertices().back().color.x, style.levels[static_cast<std::size_t>(Level::Error)].x);
	EXPECT_FLOAT_EQ(list.vertices().back().color.y, style.levels[static_cast<std::size_t>(Level::Error)].y);
}

namespace {
	class UiLogView : public UiLog {
	protected:
		void SetUp() override
		{
			UiLog::SetUp();
			view = &interface.root().addChild<LogView>(*font, history);
			add("a detail", Level::Debug);
			add("the sky", Level::Info, Category::Renderer);
			add("careful", Level::Warn);
			add("broken", Level::Error);
			add("the end", Level::Critical);
			arrange();
		}
		void arrange() { interface.arrange({ 800.0f, 300.0f }); }
		// The filters are a row at the top: the buttons, then the text.
		lattice::ui::Widget& filter(std::size_t index) { return *view->children()[0]->children()[0]->children()[index]; }
		void click(lattice::ui::Widget& widget)
		{
			interface.handle(MouseMoved{ widget.rect().x + 5.0f, widget.rect().y + 5.0f });
			interface.handle(MouseButtonPressed{ MouseButton::Left });
			interface.handle(MouseButtonReleased{ MouseButton::Left });
			arrange();
		}

		LogView* view = nullptr;
	};
}

TEST_F(UiLogView, AButtonForEachLevel)
{
	EXPECT_EQ(view->lines().lineCount(), 5u);
	click(filter(0));
	EXPECT_EQ(view->lines().line(0), "the sky");
	click(filter(1));
	EXPECT_EQ(view->lines().line(0), "careful");
	click(filter(2));
	EXPECT_EQ(view->lines().line(0), "broken");
	click(filter(3));	// the errors, and what is worse
	EXPECT_EQ(view->lines().lineCount(), 0u);
	click(filter(2));
	ASSERT_EQ(view->lines().lineCount(), 1u);
	EXPECT_EQ(view->lines().line(0), "careful");
}

TEST_F(UiLogView, AButtonForTheCategory)
{
	std::vector<std::size_t> counts;
	for (int i = 0; i < 7; ++i) {
		click(filter(4));
		counts.push_back(view->lines().lineCount());
	}
	// Core, Math, Renderer, Audio, Physics, Asset, then all of them.
	EXPECT_EQ(counts, (std::vector<std::size_t>{ 4, 0, 1, 0, 0, 0, 5 }));
}

TEST_F(UiLogView, ATextToFind)
{
	click(filter(5));
	for (const char32_t character : std::u32string(U"THE"))
		interface.handle(TextInput{ character });
	ASSERT_EQ(view->lines().lineCount(), 2u);
	EXPECT_EQ(view->lines().line(1), "the end");
	for (int i = 0; i < 3; ++i)
		interface.handle(KeyPressed{ Key::Backspace });
	EXPECT_EQ(view->lines().lineCount(), 5u);
}

TEST_F(UiLogView, TheLinesTakeTheRoomThatIsLeft)
{
	const lattice::ui::Rect& place = view->lines().rect();
	EXPECT_FLOAT_EQ(place.y + place.height, 294.0f);
	EXPECT_FLOAT_EQ(place.width, 788.0f);
	EXPECT_GT(place.height, 240.0f);
}
