#include "FilesPanel.h"

#include <cstddef>
#include <functional>
#include <utility>

#include "EditorStyle.h"

namespace lattice::editor {
	FilesPanel::FilesPanel(const ui::Font& font, FilesEvents events) : _events(std::move(events))
	{
		ui::TreeEvents tree;
		tree.onOpened = [this](std::uint64_t id) {
			if (const auto found = _byId.find(id); found != _byId.end())
				_events.onOpened(std::string(found->second));	// a copy: it can list the files again
		};
		tree.onDroppedOutside = [this](std::uint64_t id, const math::Vec2& position) {
			if (const auto found = _byId.find(id); found != _byId.end())
				_events.onDropped(std::string(found->second), position);
		};
		_tree = &addChild<ui::Tree>(font, std::move(tree), true, ui::TreeStyle{ .size = kTextSize });
	}

	std::uint64_t FilesPanel::idOf(const std::string& path)
	{
		const std::uint64_t id = std::hash<std::string>()(path);
		return id != 0 ? id : 1;
	}

	std::vector<ui::TreeItem> FilesPanel::itemsOf(const std::vector<std::string>& files)
	{
		std::vector<ui::TreeItem> items;
		std::vector<std::string> open;	// the folders of the last file, with their whole path: "Cars", "Cars/Wheels"
		for (const std::string& file : files)
		{
			std::vector<std::string> folders;
			for (std::size_t slash = file.find('/'); slash != std::string::npos; slash = file.find('/', slash + 1))
				folders.push_back(file.substr(0, slash));
			const auto nameOf = [](const std::string& path) { return path.substr(path.rfind('/') + 1); };	// npos + 1 is 0
			for (std::size_t i = 0; i < folders.size(); ++i)
				if (i >= open.size() || open[i] != folders[i])
					items.push_back({ idOf(folders[i] + "/"), nameOf(folders[i]), static_cast<std::uint32_t>(i), false });
			items.push_back({ idOf(file), nameOf(file), static_cast<std::uint32_t>(folders.size()), false });
			open = std::move(folders);
		}
		return items;
	}

	void FilesPanel::update(float deltaTime)
	{
		_age += deltaTime;
		if (_age < kPeriod)
			return;
		_age = 0.0f;
		std::vector<std::string> files = _events.list();
		if (files == _files)
			return;
		_files = std::move(files);
		_byId.clear();
		for (const std::string& file : _files)
			_byId.emplace(idOf(file), file);
		_tree->setItems(itemsOf(_files));
	}
}
