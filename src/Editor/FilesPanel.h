#pragma once

/// @file
/// FilesPanel: the assets of the project (ADR-0029, section 8).

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "Math/Vector.h"
#include "UI/Tree.h"
#include "UI/Widget.h"

namespace lattice::ui {
	class Font;
}

namespace lattice::editor {
	/// What the panel says, while the events are read. A file is its path in the folder of the assets: "Cars/Car.lmotif".
	struct FilesEvents {
		std::function<std::vector<std::string>()> list;	///< the files, in alphabetical order
		std::function<void(const std::string& file)> onOpened;	///< a double click
		std::function<void(const std::string& file, const math::Vec2& position)> onDropped;	///< dragged out of the panel, in pixels of the window
	};

	/// The files in their folders, as they are on the disk.
	class FilesPanel final : public ui::Widget {
	public:
		FilesPanel(const ui::Font& font, FilesEvents events);

		/// Lists the files again, from time to time. Once per frame.
		void update(float deltaTime);
		/// At the next update().
		void refresh() noexcept { _age = kPeriod; }
		[[nodiscard]] ui::Tree& tree() noexcept { return *_tree; }

		/// The lines of the tree: each folder before what it holds. The id of an item only depends on its path.
		[[nodiscard]] static std::vector<ui::TreeItem> itemsOf(const std::vector<std::string>& files);
		[[nodiscard]] static std::uint64_t idOf(const std::string& path);

	private:
		static constexpr float kPeriod = 2.0f;	// in seconds

		FilesEvents _events;
		ui::Tree* _tree;	// a child
		std::vector<std::string> _files;
		std::unordered_map<std::uint64_t, std::string> _byId;	// not the folders
		float _age{ kPeriod };
	};
}
