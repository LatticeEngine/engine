#pragma once

/// @file
/// EditorApp: the window of the editor and its panels (ADR-0029, section 8).

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Asset/MaterialFile.h"
#include "Asset/SceneFile.h"
#include "CommandRunner.h"
#include "EditorCamera.h"
#include "EditorSettings.h"
#include "Engine/Application.h"
#include "Engine/GameLibrary.h"
#include "Engine/Project.h"
#include "Handles.h"
#include "Math/Vector.h"
#include "Scene/ComponentTypes.h"
#include "SceneEditor.h"

namespace lattice::logging {
	class LogHistory;
}

namespace lattice::ui {
	class Button;
	class Dialog;
	class LogView;
	class Menu;
	class Row;
	class Widget;
}

namespace lattice::editor {
	class Hierarchy;
	class FilesPanel;
	class Inspector;
	class MaterialPanel;
	class PerformancePanel;
	class Tabs;
	class Viewport;

	/// How to compile the game of a project: the build folder of CMake where the editor was compiled, which has the game too.
	struct BuildTools {
		std::filesystem::path cmake;		///< Empty: the editor compiles nothing.
		std::filesystem::path folder;		///< Of the build.
		std::string configuration;			///< The one of the editor: a Release game cannot be loaded in a Debug editor.
		std::vector<std::string> options;	///< Given to the program that CMake runs, after "--".
	};

	/// Opens a project and its scene, and shows it, between the panels. Its components do not run, until Play.
	///
	/// ```
	/// +-----------------------------------------+
	/// | New  Open  Save  Undo ... Play  Build ..|
	/// +-----------+-----------------+-----------+
	/// | Hierarchy | Viewport        | Inspector |
	/// |           |                 | Material  |
	/// +-----------+-----------------+-----------+
	/// | Console, Files or Performance           |
	/// +-----------------------------------------+
	/// ```
	///
	/// | Keys | |
	/// |---|---|
	/// | Ctrl+N, Ctrl+O | another scene, new or from a file |
	/// | Ctrl+S, Ctrl+Shift+S | saves it, or saves it somewhere else |
	/// | Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z | undoes a change, does it again |
	/// | Ctrl+D, Delete | duplicates the selected node, deletes it |
	/// | W, E, R (Z, E, R on AZERTY) | the handles move, turn or scale |
	/// | F | goes to the selected node |
	/// | F5 | Play, or Stop |
	/// | Escape | Stop |
	///
	/// Before the changes are lost, it asks whether to save them.
	///
	/// The components of the game come from its DLL, next to the editor. It is loaded again each time it is compiled, by "Build code"
	/// or by Visual Studio: the scene is kept in memory, and made again with the new code. The user is asked first, once per project: that
	/// code can do all that a program can.
	///
	/// During Play, the scene runs as in the game, seen by its own camera, and the viewport has the mouse and the keys. Stop puts it back as
	/// it was: what was changed in the meantime is lost.
	class EditorApp : public engine::Application {
	public:
		/// @param file the .lattice or .lscene file to open. If it cannot be read, the editor opens without a scene, and the Console says why.
		/// @param history the messages that the Console shows.
		EditorApp(const engine::ApplicationDesc& desc, std::filesystem::path file, std::shared_ptr<const logging::LogHistory> history, BuildTools tools = {});
		/// Destroys the scene, then closes the DLL of the game, whose code it uses.
		~EditorApp() override;

		/// Only valid after onStartup().
		[[nodiscard]] Viewport& viewport() noexcept { return *_viewport; }
		/// The same.
		[[nodiscard]] ui::LogView& console() noexcept { return *_console; }
		[[nodiscard]] Hierarchy& hierarchy() noexcept { return *_hierarchy; }
		[[nodiscard]] Inspector& inspector() noexcept { return *_inspector; }
		[[nodiscard]] FilesPanel& files() noexcept { return *_files; }
		[[nodiscard]] MaterialPanel& material() noexcept { return *_material; }
		[[nodiscard]] PerformancePanel& performance() noexcept { return *_performance; }
		/// The Console, the Files and the Performance, in this order.
		[[nodiscard]] Tabs& bottomTabs() noexcept { return *_bottom; }
		/// The Inspector and the Material.
		[[nodiscard]] Tabs& rightTabs() noexcept { return *_right; }
		[[nodiscard]] ui::Menu& menu() noexcept { return *_menu; }
		[[nodiscard]] ui::Dialog& dialog() noexcept { return *_dialog; }
		[[nodiscard]] EditorCamera& camera() noexcept { return _camera; }
		/// Every change of the scene goes through it.
		[[nodiscard]] SceneEditor& editor() noexcept { return _editor; }
		/// The file of the scene. Empty for a new one that was never saved.
		[[nodiscard]] const std::filesystem::path& sceneFile() const noexcept { return _sceneFile; }

		/// The project that is open. Null if there is none.
		[[nodiscard]] const engine::Project* project() const noexcept { return _project ? &*_project : nullptr; }
		/// Whether the components of the game are known.
		[[nodiscard]] bool isGameLoaded() const noexcept { return _game && _game->isLoaded(); }

		/// Opens a project and its first scene, without asking to save the changes. The code of the game is loaded if the user trusts it.
		/// @return false if the file cannot be read: nothing changes and the Console says why.
		bool openProject(const std::filesystem::path& file);
		/// Compiles the DLL of the game. It is then loaded again by itself.
		void buildCode() { build(false); }
		/// Makes the zip of the game for its players, in Release, and starts it once to check it. The Console says where it is.
		void buildGame() { build(true); }
		/// Whether something is being compiled.
		[[nodiscard]] bool isBuilding() const noexcept { return _runner.isRunning(); }

		/// Runs the scene. Nothing happens if it already does.
		void play();
		/// Puts it back as it was before play().
		void stop();
		[[nodiscard]] bool isPlaying() const noexcept { return _played.has_value(); }

		/// Replaces the scene by an empty one, without asking.
		void newScene();
		/// Replaces the scene by the one of a file, without asking. If it cannot be read, nothing changes and the Console says why.
		bool openScene(const std::filesystem::path& file);
		/// Writes the scene in its file. Asks where if it has none.
		/// @return false if it is not saved.
		bool save();
		/// Asks where, then writes the scene there. It becomes its file.
		bool saveAs();

	protected:
		void onStartup() override;
		void onEvent(const platform::Event& event) override;
		bool onCloseRequested() override;
		void onUpdate(float deltaTime) override;
		/// Where the editor keeps its settings: the folder of the user. The tests have their own.
		[[nodiscard]] virtual std::filesystem::path settingsFolder() const;
		/// Asks the user for a .lscene file to write, or for one or a .lattice to read. The tests answer without a window.
		virtual std::optional<std::filesystem::path> askSceneFile(bool toSave);
		void onRenderScene(const renderer::RenderTargets& window) override;
		/// Runs something at the next onUpdate(): not while an event is handled by a widget that it could destroy, nor while the events are read.
		void later(std::function<void()> action) { _later.push_back(std::move(action)); }

	private:
		void makePanels();
		// Adds to parent a panel with its name above it. Returns the place of what it holds.
		ui::Widget& addPanel(ui::Widget& parent, std::string title);
		Tabs& addTabs(ui::Widget& parent);
		void makeToolbar(ui::Row& row);
		void updatePanels(float deltaTime);
		// A file of the assets, "Cars/Car.lmotif": the one of the project if it has it, or else the one that the engine reads.
		[[nodiscard]] std::filesystem::path sourceOf(const std::string& file);
		[[nodiscard]] std::vector<std::string> listFiles();
		// Opens a file of the panel.
		void openFile(const std::string& file);
		// Adds a model where it is dropped, or gives a material to an object.
		void dropFile(const std::string& file, const math::Vec2& position);
		void addModel(const std::string& file, const math::Vec3& position);
		bool writeMaterial(const std::string& name, const asset::MaterialData& data);
		void askOpen();
		// By its extension.
		bool open(const std::filesystem::path& file);
		// Asks something, once the questions before it have their answer.
		void ask(std::string text, std::vector<std::string> answers, std::function<void(std::size_t)> onAnswer);
		// Runs next if the user trusts the code of the project, now or already.
		void whenTrusted(std::function<void()> next);
		// Loads the DLL of the game, in place of the one that is loaded, and makes the scene again with it.
		void loadGame();
		// Loads it if it was compiled again.
		void checkGame(float deltaTime);
		void build(bool isPackage);
		// Without the game: destroys the scene.
		void closeGame();
		// Proposes the scene that the last run kept, if it stopped too early.
		void askRecovery(EditorSettings::Recovery kept);
		void clearScene();
		void showTitle();
		// Runs next once the changes are saved, or if the user does not want them.
		void whenSaved(std::function<void()> next);
		void setHandles(HandleMode mode);

		std::filesystem::path _file;	// to open in onStartup()
		std::filesystem::path _sceneFile;
		std::shared_ptr<const logging::LogHistory> _history;
		EditorCamera _camera;
		BuildTools _tools;
		EditorSettings _settings{ {} };
		std::optional<engine::Project> _project;
		std::optional<engine::GameLibrary> _game;	// the one of _project, if it has one
		bool _isGameTrusted{ false };
		float _sinceCheck{ 0.0f };	// in seconds, since the last checkGame()
		bool _hasGameChanged{ false };	// at the last one
		scene::ComponentTypes _types;	// after _game: destroyed before it
		SceneEditor _editor;
		// These belong to widgets().
		Viewport* _viewport{ nullptr };
		ui::LogView* _console{ nullptr };
		Hierarchy* _hierarchy{ nullptr };
		Inspector* _inspector{ nullptr };
		FilesPanel* _files{ nullptr };
		MaterialPanel* _material{ nullptr };
		PerformancePanel* _performance{ nullptr };
		Tabs* _bottom{ nullptr };
		Tabs* _right{ nullptr };
		ui::Menu* _menu{ nullptr };
		ui::Button* _undo{ nullptr };
		ui::Button* _redo{ nullptr };
		ui::Dialog* _dialog{ nullptr };
		std::array<ui::Button*, 3> _modes{};	// by HandleMode
		ui::Button* _axes{ nullptr };
		ui::Button* _playButton{ nullptr };
		ui::Button* _buildButton{ nullptr };
		struct Question {
			std::string text;
			std::vector<std::string> answers;
			std::function<void(std::size_t)> onAnswer;
		};
		std::vector<Question> _questions;	// that wait for the one that is shown
		std::optional<asset::SceneData> _played;	// the scene as it was before Play
		std::size_t _nodeCount{ 0 };	// during Play, at the last frame
		CommandRunner _runner;
		std::vector<std::function<void()>> _later;
		std::string _title;	// the one of the window
	};
}
