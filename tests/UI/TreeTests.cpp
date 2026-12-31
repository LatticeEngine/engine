#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "Platform/Event.h"
#include "UI/DrawList.h"
#include "UI/Font.h"
#include "UI/GlyphAtlas.h"
#include "UI/Interface.h"
#include "UI/Tree.h"

// ADR-0029, step 11: the tree of the nodes. No window needed.

namespace {
	using lattice::math::Vec2;
	using lattice::platform::Key;
	using lattice::platform::KeyPressed;
	using lattice::platform::MouseButton;
	using lattice::platform::MouseButtonPressed;
	using lattice::platform::MouseButtonReleased;
	using lattice::platform::MouseMoved;
	using lattice::platform::MouseWheel;
	using lattice::ui::Tree;
	using lattice::ui::TreeItem;
	using lattice::ui::TreePlace;
	using Id = std::optional<std::uint64_t>;

	// car (1): wheel (2): tyre (3), door (4); tree (5)
	class UiTree : public testing::Test {
	protected:
		void SetUp() override
		{
			font = lattice::ui::Font::load(LATTICE_ROBOTO);
			ASSERT_TRUE(font.has_value());
			lattice::ui::TreeEvents events;
			events.onSelected = [this](Id id) { selected.push_back(id); };
			events.onOpened = [this](std::uint64_t id) { opened.push_back(id); };
			events.onMenu = [this](Id id, const Vec2&) { menus.push_back(id); };
			events.onMoved = [this](std::uint64_t id, std::uint64_t target, TreePlace place) { moved.emplace_back(id, target, place); };
			events.onDroppedOutside = [this](std::uint64_t id, const Vec2& position) { outside.emplace_back(id, position.x); };
			tree = &interface.root().addChild<Tree>(*font, events);
			tree->setItems({ { 1, "car", 0 }, { 2, "wheel", 1 }, { 3, "tyre", 2 }, { 4, "door", 1 }, { 5, "tree", 0 } });
			arrange();
		}
		void arrange(float height = 400.0f) { interface.arrange({ 200.0f, height }); }

		std::vector<std::uint64_t> shown() const
		{
			std::vector<std::uint64_t> ids;
			for (const std::size_t line : tree->lines())
				ids.push_back(tree->items()[line].id);
			return ids;
		}
		// part: 0 for the top of the line, 1 for its bottom.
		Vec2 on(std::size_t line, float part = 0.5f, float x = 120.0f) const { return { x, tree->lineRect(line).y + tree->lineRect(line).height * part }; }
		void down(const Vec2& at, MouseButton button = MouseButton::Left)
		{
			interface.handle(MouseMoved{ at.x, at.y });
			interface.handle(MouseButtonPressed{ button });
		}
		void up(const Vec2& at, MouseButton button = MouseButton::Left)
		{
			interface.handle(MouseMoved{ at.x, at.y });
			interface.handle(MouseButtonReleased{ button });
		}
		void click(const Vec2& at)
		{
			down(at);
			up(at);
		}
		void drag(const Vec2& from, const Vec2& to)
		{
			down(from);
			up(to);
		}
		void key(Key pressed) { interface.handle(KeyPressed{ pressed }); }

		std::optional<lattice::ui::Font> font;
		lattice::ui::Interface interface;
		Tree* tree = nullptr;
		std::vector<Id> selected;
		std::vector<std::uint64_t> opened;
		std::vector<Id> menus;
		std::vector<std::tuple<std::uint64_t, std::uint64_t, TreePlace>> moved;
		std::vector<std::pair<std::uint64_t, float>> outside;
	};
}

TEST_F(UiTree, ClosingAnItemHidesAllThatIsInside)
{
	EXPECT_EQ(shown(), (std::vector<std::uint64_t>{ 1, 2, 3, 4, 5 }));
	click(on(0, 0.5f, 10.0f));	// the arrow of the car
	EXPECT_EQ(shown(), (std::vector<std::uint64_t>{ 1, 5 }));
	EXPECT_TRUE(selected.empty());	// it does not select
	click(on(0, 0.5f, 10.0f));
	EXPECT_EQ(shown().size(), 5u);
}

TEST_F(UiTree, WhatIsClosedStaysClosedWithOtherItems)
{
	tree->setOpen(1, false);
	tree->select(5);
	tree->setItems({ { 9, "new", 0 }, { 1, "car", 0 }, { 2, "wheel", 1 }, { 5, "tree", 0 } });
	EXPECT_EQ(shown(), (std::vector<std::uint64_t>{ 9, 1, 5 }));
	EXPECT_EQ(tree->selected(), Id(5));
	tree->setItems({ { 9, "new", 0 } });
	EXPECT_EQ(tree->selected(), Id());
}

TEST_F(UiTree, AClickSelects)
{
	click(on(1));
	click(on(1));	// the same: nothing new
	click({ 100.0f, 390.0f });	// below the last one
	EXPECT_EQ(selected, (std::vector<Id>{ 2, {} }));
}

TEST_F(UiTree, SelectingFromTheCodeOpensTheParentsAndSaysNothing)
{
	tree->setOpen(2, false);
	tree->setOpen(1, false);
	tree->select(3);
	EXPECT_EQ(shown().size(), 5u);
	EXPECT_EQ(tree->selected(), Id(3));
	EXPECT_TRUE(selected.empty());
	tree->select(77);	// there is none
	EXPECT_EQ(tree->selected(), Id());
}

TEST_F(UiTree, TwoQuickClicksOpen)
{
	click(on(4));
	EXPECT_TRUE(opened.empty());
	click(on(4));
	EXPECT_EQ(opened, std::vector<std::uint64_t>{ 5 });
	click(on(4));	// the first of another double click
	EXPECT_EQ(opened.size(), 1u);
	click(on(1));
	EXPECT_EQ(opened.size(), 1u);
}

TEST_F(UiTree, TheRightButtonSelectsThenOpensTheMenu)
{
	down(on(3), MouseButton::Right);
	up(on(3), MouseButton::Right);
	EXPECT_EQ(selected, std::vector<Id>{ 4 });
	EXPECT_EQ(menus, std::vector<Id>{ 4 });
}

TEST_F(UiTree, AnItemIsDroppedBeforeInsideOrAfter)
{
	drag(on(4), on(3, 0.1f));
	drag(on(4), on(3, 0.5f));
	drag(on(4), on(3, 0.9f));
	ASSERT_EQ(moved.size(), 3u);
	EXPECT_EQ(moved[0], std::make_tuple(5u, 4u, TreePlace::Before));
	EXPECT_EQ(moved[1], std::make_tuple(5u, 4u, TreePlace::Inside));
	EXPECT_EQ(moved[2], std::make_tuple(5u, 4u, TreePlace::After));
}

TEST_F(UiTree, AnItemIsNotDroppedInsideItself)
{
	drag(on(0), on(2));
	drag(on(0), on(0, 0.9f));
	drag(on(0), { 100.0f, 390.0f });
	EXPECT_TRUE(moved.empty());
	drag(on(0), { 500.0f, 20.0f });
	ASSERT_EQ(outside.size(), 1u);
	EXPECT_EQ(outside[0].first, 1u);
	EXPECT_FLOAT_EQ(outside[0].second, 500.0f);
}

TEST_F(UiTree, TheArrowsMoveTheChoice)
{
	click(on(0));
	key(Key::Down);
	key(Key::Right);	// into the wheel
	EXPECT_EQ(tree->selected(), Id(3));
	key(Key::Left);
	EXPECT_EQ(tree->selected(), Id(2));
	key(Key::Left);
	EXPECT_EQ(shown(), (std::vector<std::uint64_t>{ 1, 2, 4, 5 }));
	key(Key::Right);
	EXPECT_EQ(shown().size(), 5u);
	key(Key::End);
	key(Key::Down);
	EXPECT_EQ(tree->selected(), Id(5));
	key(Key::Home);
	key(Key::Up);
	EXPECT_EQ(tree->selected(), Id(1));
	key(Key::Enter);
	EXPECT_EQ(opened, std::vector<std::uint64_t>{ 1 });
	EXPECT_FALSE(interface.handle(KeyPressed{ Key::Delete }));	// for the program
}

TEST_F(UiTree, OnlyTheLinesThatAreSeenAreDrawn)
{
	const auto letters = [this](std::size_t count) {
		std::vector<TreeItem> items;
		for (std::size_t i = 0; i < count; ++i)
			items.push_back({ i + 1, "same", 0 });
		tree->setItems(items);
		arrange(100.0f);
		lattice::ui::DrawList list;
		lattice::ui::GlyphAtlas atlas{ 256 };
		list.begin({ 200.0f, 100.0f });
		interface.draw({ list, atlas });
		return list.vertices().size();
	};
	const std::size_t few = letters(20);
	EXPECT_EQ(letters(5'000), few);
	tree->select(5'000);
	EXPECT_LE(tree->lineRect(4'999).y + tree->lineRect(4'999).height, 100.5f);
	interface.handle(MouseMoved{ 50.0f, 50.0f });
	interface.handle(MouseWheel{ 10'000.0f });
	EXPECT_FLOAT_EQ(tree->lineRect(0).y, 0.0f);
}
