#pragma once

/// @file
/// EditorApp: the window of the editor and its panels (ADR-0029, section 8).

#include <filesystem>
#include <memory>
#include <string>

#include "EditorCamera.h"
#include "Engine/Application.h"

namespace lattice::logging {
	class LogHistory;
}

namespace lattice::ui {
	class LogView;
	class Widget;
}

namespace lattice::editor {
	class Viewport;

	/// Opens a scene and shows it, between the panels. Its components do not run: nothing moves.
	///
	/// ```
	/// +-----------+-----------------+-----------+
	/// | Hierarchy | Viewport        | Inspector |
	/// +-----------+-----------------+-----------+
	/// | Console                                 |
	/// +-----------------------------------------+
	/// ```
	///
	/// Hierarchy and Inspector are empty until step 11.
	class EditorApp : public engine::Application {
	public:
		/// @param sceneFile the .lscene file to open. If it cannot be read, the editor opens without a scene, and the Console says why.
		/// @param history the messages that the Console shows.
		EditorApp(const engine::ApplicationDesc& desc, std::filesystem::path sceneFile, std::shared_ptr<const logging::LogHistory> history);

		/// Only valid after onStartup().
		[[nodiscard]] Viewport& viewport() noexcept { return *_viewport; }
		/// The same.
		[[nodiscard]] ui::LogView& console() noexcept { return *_console; }
		[[nodiscard]] EditorCamera& camera() noexcept { return _camera; }

	protected:
		void onStartup() override;
		void onRenderScene(const renderer::RenderTargets& window) override;

	private:
		void makePanels();
		// Adds to parent a panel with its name above it. Returns the place of what it holds.
		ui::Widget& addPanel(ui::Widget& parent, std::string title);
		void openScene();

		std::filesystem::path _sceneFile;
		std::shared_ptr<const logging::LogHistory> _history;
		EditorCamera _camera;
		// These belong to widgets().
		Viewport* _viewport{ nullptr };
		ui::LogView* _console{ nullptr };
	};
}
