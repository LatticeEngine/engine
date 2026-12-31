#pragma once

/// @file
/// MaterialPanel: the values and the images of a material (ADR-0029, section 8).

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "Asset/MaterialFile.h"
#include "RHI/Format.h"
#include "UI/Widget.h"

namespace lattice::asset {
	class AssetManager;
}

namespace lattice::renderer {
	class Renderer;
}

namespace lattice::rhi {
	class Device;
}

namespace lattice::ui {
	class Column;
	class Font;
	class Menu;
	class ScrollArea;
}

namespace lattice::editor {
	class MaterialPreview;
	class SceneEditor;

	/// Shows a .lmaterial file, and changes it. The objects of the scene that use it change at once, and the file is written as soon as the mouse
	/// lets go: there is nothing to save. Each change can be undone, with those of the scene.
	class MaterialPanel final : public ui::Widget {
	public:
		/// What it uses, which must outlive it.
		struct Context {
			SceneEditor& editor;
			ui::Menu& menu;
			asset::AssetManager& assets;
			renderer::Renderer& renderer;
			rhi::Device& device;
			rhi::Format format;		///< of the preview: RendererDesc::targetFormat
			/// The files of the assets.
			std::function<std::vector<std::string>()> files;
			/// Writes a material wherever it must be: in the project, and where the engine reads it.
			/// @return false if it could not, which the log says.
			std::function<bool(const std::string& name, const asset::MaterialData& data)> write;
		};
		MaterialPanel(const ui::Font& font, Context context);

		/// Shows another material.
		/// @param name its file, in the folder of the assets: "Woods/Oak.lmaterial".
		void open(const std::string& name);
		/// Writes a new material, with a name that no file has, and shows it.
		void create();
		/// The file that is shown. Empty if there is none.
		[[nodiscard]] const std::string& name() const noexcept { return _name; }
		/// What it holds now, with all the values of its surface.
		[[nodiscard]] const asset::MaterialData& data() const noexcept { return _data; }

		/// Changes the material that is shown.
		/// @param isDone false while the user still moves the mouse: all the changes until the next true are one.
		void change(asset::MaterialData data, bool isDone = true);

		/// Shows what an event has changed. Once per frame, between the events and the drawing.
		void update();
		[[nodiscard]] MaterialPreview& preview() noexcept { return *_preview; }

	private:
		void rebuild();
		void addNumbers(ui::Column& column, std::size_t value);
		void addImage(ui::Column& column, const std::string& texture);
		// Gives a material these values, wherever it is shown, and writes its file if it must be.
		void apply(const std::string& name, const asset::MaterialData& data, bool isWritten);

		const ui::Font& _font;
		Context _context;
		// These belong to the widget.
		MaterialPreview* _preview;
		ui::ScrollArea* _area;
		std::string _name;
		asset::MaterialData _data;
		std::optional<asset::MaterialData> _before;	// what it was before the mouse moved
		std::vector<std::string> _textures;	// those of its surface
		bool _isOld{ true };	// the widgets must be made again
	};
}
