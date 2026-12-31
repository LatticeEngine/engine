#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "FilesPanel.h"

// ADR-0029, section 8: the files, in their folders.

using lattice::editor::FilesPanel;

TEST(EditorFilesPanel, PutsTheFilesInTheirFolders)
{
	const auto items = FilesPanel::itemsOf({ "Cars/Car.lmotif", "Cars/Parts/Wheel.lmotif", "Cars/Zebra.png", "Demo.lscene", "Woods/Oak.lmaterial" });
	std::vector<std::pair<std::string, std::uint32_t>> lines;
	for (const auto& item : items)
		lines.emplace_back(item.text, item.depth);
	EXPECT_EQ(lines, (std::vector<std::pair<std::string, std::uint32_t>>{ { "Cars", 0 }, { "Car.lmotif", 1 }, { "Parts", 1 }, { "Wheel.lmotif", 2 }, { "Zebra.png", 1 },
		{ "Demo.lscene", 0 }, { "Woods", 0 }, { "Oak.lmaterial", 1 } }));
}

// The same names in two folders are two items, and a new file does not change the others.
TEST(EditorFilesPanel, AnItemKeepsItsId)
{
	const auto items = FilesPanel::itemsOf({ "A/Same/File", "B/Same/File" });
	ASSERT_EQ(items.size(), 6u);
	EXPECT_NE(items[1].id, items[4].id);
	EXPECT_NE(items[2].id, items[5].id);
	EXPECT_EQ(items[2].id, FilesPanel::idOf("A/Same/File"));
}
