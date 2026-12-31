#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <vector>

#include "UI/RowPacker.h"

// ADR-0029, section 7: where each letter goes in the image that holds them all.

namespace {
	using lattice::ui::PackedPlace;
	using lattice::ui::RowPacker;

	void expectAt(const std::optional<PackedPlace>& place, std::uint32_t x, std::uint32_t y)
	{
		ASSERT_TRUE(place.has_value()) << "no room";
		EXPECT_EQ(place->x, x);
		EXPECT_EQ(place->y, y);
	}
}

TEST(UiRowPacker, TheFirstOneIsInTheCorner)
{
	RowPacker packer(100, 100);
	expectAt(packer.add(10, 20), 0, 0);
}

TEST(UiRowPacker, TheNextOneIsOnTheRight)
{
	RowPacker packer(100, 100);
	(void)packer.add(10, 20);
	expectAt(packer.add(30, 5), 11, 0);	// one empty pixel between them
	expectAt(packer.add(1, 1), 42, 0);
}

TEST(UiRowPacker, ANewRowStartsBelowTheTallest)
{
	RowPacker packer(100, 100);
	(void)packer.add(40, 10);
	(void)packer.add(40, 25);	// the tallest is not the last one
	(void)packer.add(10, 5);
	expectAt(packer.add(20, 10), 0, 26);
	expectAt(packer.add(20, 10), 21, 26);
	expectAt(packer.add(70, 10), 0, 37);	// the second row has its own height
}

TEST(UiRowPacker, ARowCanBeFilledToItsLastPixel)
{
	RowPacker packer(100, 100);
	(void)packer.add(49, 10);
	expectAt(packer.add(50, 10), 50, 0);
	expectAt(packer.add(100, 89), 0, 11);	// nor is anything lost at the bottom
	EXPECT_FALSE(packer.add(1, 1).has_value());
}

TEST(UiRowPacker, WhatIsTooLargeIsRefused)
{
	RowPacker packer(100, 50);
	EXPECT_FALSE(packer.add(101, 1).has_value());
	EXPECT_FALSE(packer.add(1, 51).has_value());
	EXPECT_FALSE(packer.add(0xFFFFFFFF, 0xFFFFFFFF).has_value());
	expectAt(packer.add(100, 50), 0, 0);
}

TEST(UiRowPacker, ARefusalChangesNothing)
{
	RowPacker packer(100, 30);
	(void)packer.add(50, 20);
	EXPECT_FALSE(packer.add(60, 20).has_value());	// neither on the right, nor below
	expectAt(packer.add(20, 20), 51, 0);
}

// Many sizes: each image is inside, and at least one pixel away from the others.
TEST(UiRowPacker, NoneTouchesAnother)
{
	struct Image {
		std::uint32_t left, top, right, bottom;
	};
	RowPacker packer(200, 200);
	std::vector<Image> images;
	for (std::uint32_t i = 0; i < 1000; ++i) {
		const std::uint32_t width = 1 + i * 7 % 13;
		const std::uint32_t height = 1 + i * 5 % 17;
		if (const std::optional<PackedPlace> place = packer.add(width, height))
			images.push_back({ place->x, place->y, place->x + width, place->y + height });
	}
	EXPECT_GT(images.size(), 150u);
	int wrong = 0;
	for (std::size_t i = 0; i < images.size(); ++i) {
		const Image& a = images[i];
		wrong += a.right > 200 || a.bottom > 200 ? 1 : 0;
		for (std::size_t j = 0; j < i; ++j) {
			const Image& b = images[j];
			const bool isApart = a.left > b.right || b.left > a.right || a.top > b.bottom || b.top > a.bottom;
			wrong += isApart ? 0 : 1;
		}
	}
	EXPECT_EQ(wrong, 0);
}
