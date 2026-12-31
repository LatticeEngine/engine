#include "EditorApp.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <system_error>
#include <utility>
#include <variant>

#include "Asset/AssetManager.h"
#include "Asset/Motif.h"
#include "Asset/SceneConversion.h"
#include "Asset/SceneFile.h"
#include "EditorStyle.h"
#include "FilesPanel.h"
#include "Hierarchy.h"
#include "Inspector.h"
#include "Logging/LogHistory.h"
#include "Logging/Logger.h"
#include "MaterialPanel.h"
#include "MaterialPreview.h"
#include "PerformancePanel.h"
#include "Platform/Event.h"
#include "Platform/FileDialog.h"
#include "Platform/Key.h"
#include "Platform/Platform.h"
#include "Renderer/MeshComponent.h"
#include "Renderer/RegisterComponents.h"
#include "Renderer/Renderer.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Node.h"
#include "Scene/Scene.h"
#include "Scene/Transform.h"
#include "Tabs.h"
#include "UI/Button.h"
#include "UI/Dialog.h"
#include "UI/LogView.h"
#include "UI/Menu.h"
#include "UI/Panel.h"
#include "UI/Shortcut.h"
#include "UI/Splitter.h"
#include "UI/Stack.h"
#include "UI/Text.h"
#include "Viewport.h"

namespace lattice::editor {
	namespace {
		scene::ComponentTypes engineTypes()
		{
			// Without the DLL of the game, its components are kept as they are in the file, and do nothing.
			scene::ComponentTypes types;
			scene::registerComponents(types);
			renderer::registerComponents(types);
			return types;
		}

		engine::ApplicationDesc withTriangles(engine::ApplicationDesc desc)
		{
			desc.keepsTriangles = true;	// to click on the objects
			return desc;
		}
	}

	EditorApp::EditorApp(const engine::ApplicationDesc& desc, std::filesystem::path file, std::shared_ptr<const logging::LogHistory> history, BuildTools tools)
		: Application(withTriangles(desc)), _file(std::move(file)), _history(std::move(history)), _tools(std::move(tools)), _types(engineTypes()), _editor(scene(), _types)
	{
		setSceneRunning(false);		// until Play
	}

	EditorApp::~EditorApp()
	{
		closeGame();	// the scene belongs to Application, which lives longer than the code of its components
	}

	void EditorApp::onStartup()
	{
		makePanels();
		_settings = EditorSettings(settingsFolder());
		std::optional<EditorSettings::Recovery> kept = _settings.keptScene();	// first: loading a game keeps another one in its place
		if (!_file.empty())
			open(_file);
		if (kept)
			askRecovery(std::move(*kept));
	}

	std::filesystem::path EditorApp::settingsFolder() const
	{
		const std::filesystem::path folder = platform::userDataDirectory("lattice_editor");
		return folder.empty() ? folder : folder / "settings";
	}

	void EditorApp::makePanels()
	{
		using ui::Direction;
		using ui::Side;
		using ui::Splitter;

		auto& window = widgets().addChild<ui::Column>();
		_menu = &widgets().addChild<ui::Menu>(font());	// over the rest
		_dialog = &widgets().addChild<ui::Dialog>(font());
		makeToolbar(window.addChild<ui::Panel>(grey(0.155f)).addChild<ui::Row>(ui::StackSpace{ .padding = 4.0f, .between = 4.0f }));
		auto& rows = window.addChild<Splitter>(Direction::Down, Side::Second, 240.0f);
		rows.setFilling(true);
		auto& columns = rows.addChild<Splitter>(Direction::Right, Side::First, 240.0f);
		_hierarchy = &addPanel(columns, "Hierarchy").addChild<Hierarchy>(font(), _editor, *_menu, [this] {
			const ui::Rect& place = _viewport->rect();
			return _viewport->placeAt({ place.x + place.width / 2.0f, place.y + place.height * 0.6f });
		});
		auto& middle = columns.addChild<Splitter>(Direction::Right, Side::Second, 340.0f);
		_viewport = &middle.addChild<Viewport>(device(), swapChain().format(), renderer(), _camera, _editor);
		_right = &addTabs(middle);
		_inspector = &_right->add("Inspector").addChild<Inspector>(font(), _editor, *_menu, [this](scene::FieldAsset kind) {
			return kind == scene::FieldAsset::Mesh ? assets().meshNames() : assets().materialNames();
		});
		_material = &_right->add("Material").addChild<MaterialPanel>(font(), MaterialPanel::Context{ .editor = _editor, .menu = *_menu, .assets = assets(),
			.renderer = renderer(), .device = device(), .format = swapChain().format(), .files = [this] { return listFiles(); },
			.write = [this](const std::string& name, const asset::MaterialData& data) { return writeMaterial(name, data); } });

		_bottom = &addTabs(rows);
		_console = &_bottom->add("Console").addChild<ui::LogView>(font(), _history);
		_files = &_bottom->add("Files").addChild<FilesPanel>(font(), FilesEvents{ .list = [this] { return listFiles(); },
			.onOpened = [this](const std::string& file) { openFile(file); },
			.onDropped = [this](const std::string& file, const math::Vec2& position) { dropFile(file, position); } });
		_performance = &_bottom->add("Performance").addChild<PerformancePanel>(font());
	}

	Tabs& EditorApp::addTabs(ui::Widget& parent)
	{
		auto& panel = parent.addChild<ui::Panel>(grey(0.115f));
		panel.setClipped(true);
		return panel.addChild<Tabs>(font());
	}

	// ---- The files ---------------------------------------------------------------------------

	std::filesystem::path EditorApp::sourceOf(const std::string& file)
	{
		std::error_code ignored;
		if (_project && std::filesystem::exists(_project->assets / pathOf(file), ignored))
			return _project->assets / pathOf(file);
		return assets().folder() / pathOf(file);
	}

	std::vector<std::string> EditorApp::listFiles()
	{
		std::vector<std::string> files = assets().files();
		if (_project)
		{
			// The scenes that were saved since the last compilation, which copies them.
			std::error_code error;
			std::filesystem::recursive_directory_iterator file(_project->assets, error);
			for (; !error && file != std::filesystem::recursive_directory_iterator(); file.increment(error))
				if (file->path().extension() == ".lscene")
					files.push_back(textOf(file->path().lexically_relative(_project->assets)));
			std::ranges::sort(files);
			const auto twice = std::ranges::unique(files);
			files.erase(twice.begin(), twice.end());
		}
		return files;
	}

	void EditorApp::openFile(const std::string& file)
	{
		if (file.ends_with(".lscene"))
			later([this, path = sourceOf(file)] { whenSaved([this, path] { openScene(path); }); });
		else if (file.ends_with(".lmaterial"))
		{
			_material->open(file);
			_right->show(1);
		}
		else if (file.ends_with(".lmotif"))
			addModel(file, _viewport->placeAt({ _viewport->rect().x + _viewport->rect().width / 2.0f, _viewport->rect().y + _viewport->rect().height * 0.6f }));
	}

	void EditorApp::dropFile(const std::string& file, const math::Vec2& position)
	{
		if (!_viewport->rect().contains(position))
			return;
		if (file.ends_with(".lmotif"))
		{
			addModel(file, _viewport->placeAt(position));
			return;
		}
		scene::Node* const node = file.ends_with(".lmaterial") ? _viewport->nodeAt(position) : nullptr;
		if (node == nullptr)
			return;
		const std::vector<scene::Component*> components = SceneEditor::componentsOf(*node);
		for (std::size_t i = 0; i < components.size(); ++i)
			if (dynamic_cast<renderer::MeshComponent*>(components[i]) != nullptr)
			{
				_editor.select(node->id());
				_editor.setField(node->id(), i, "material", file);
				return;
			}
	}

	void EditorApp::addModel(const std::string& file, const math::Vec3& position)
	{
		const asset::MotifRef motif = assets().loadMotif(pathOf(file));
		if (motif == nullptr)
			return;	// logged
		// Made once, to know its nodes: the change makes them again, and can be undone.
		scene::Node& node = motif->instantiate(scene());
		node.transform()->setPosition(position);
		asset::giveIds(scene());
		asset::SceneData nodes = asset::captureNode(node, _types);
		scene().destroy(node);
		scene().flushDestroyed();
		_editor.addNodes(std::move(nodes), 0, "Add");
	}

	bool EditorApp::writeMaterial(const std::string& name, const asset::MaterialData& data)
	{
		// In the project, and in the copy that the engine reads: the next compilation makes them the same anyway.
		const std::filesystem::path read = assets().folder() / pathOf(name);
		const std::filesystem::path kept = _project ? _project->assets / pathOf(name) : read;
		std::error_code ignored;
		std::filesystem::create_directories(kept.parent_path(), ignored);
		_files->refresh();
		return asset::saveMaterialFile(kept, data) && (kept == read || asset::saveMaterialFile(read, data));
	}

	ui::Widget& EditorApp::addPanel(ui::Widget& parent, std::string title)
	{
		auto& panel = parent.addChild<ui::Panel>(grey(0.115f));
		panel.setClipped(true);	// a panel can be made very small
		auto& column = panel.addChild<ui::Column>();
		column.addChild<ui::Panel>(grey(0.155f)).addChild<ui::Row>(ui::StackSpace{ .padding = 5.0f })
			.addChild<ui::Text>(font(), std::move(title), ui::TextStyle{ .size = 14.0f });
		auto& content = column.addChild<ui::Widget>();
		content.setFilling(true);
		return content;
	}

	void EditorApp::clearScene()
	{
		for (std::size_t i = 0; i < scene().root().childCount(); ++i)
			scene().destroy(scene().root().child(i));
		scene().flushDestroyed();
	}

	bool EditorApp::open(const std::filesystem::path& file)
	{
		return file.extension() == ".lattice" ? openProject(file) : openScene(file);
	}

	// ---- The project and its game ------------------------------------------------------------

	bool EditorApp::openProject(const std::filesystem::path& file)
	{
		std::error_code error;
		const std::filesystem::path full = std::filesystem::absolute(file, error);	// the folder of the DLL must be a full path
		std::optional<engine::Project> project = engine::loadProject(error ? file : full);
		if (!project)
			return false;	// logged

		newScene();
		closeGame();
		_project = std::move(project);
		LATTICE_LOG_INFO(Core, "The project {} is open", _project->name);
		if (!_project->game.empty())
		{
			const std::filesystem::path folder = platform::executableDirectory();
			_game.emplace(folder / (_project->library() + ".dll"), folder / "loaded" / "editor");
			whenTrusted([this] {
				_isGameTrusted = true;
				loadGame();
			});
		}
		if (!_project->scene.empty())
			openScene(_project->assets / _project->scene);
		return true;
	}

	void EditorApp::whenTrusted(std::function<void()> next)
	{
		if (_settings.isTrusted(_project->file) || _isGameTrusted)
		{
			next();
			return;
		}
		ask(std::format("Run the code of {}? It can do all that a program can: only accept if you know where it comes from.", _project->name),
			{ "Run its code", "Open without it" }, [this, file = _project->file, next = std::move(next)](std::size_t answer) {
			if (answer != 0)
			{
				LATTICE_LOG_INFO(Core, "The components of the game are not known: they do nothing, and are saved as they are");
				return;
			}
			later([this, file, next] {
				if (!_project || _project->file != file)
					return;	// another one was opened in the meantime
				_settings.trust(file);
				next();
			});
		});
	}

	void EditorApp::loadGame()
	{
		stop();
		const asset::SceneData data = asset::captureScene(scene(), _types);
		_settings.keepScene(data, _sceneFile);
		// Nothing of the old code may be left when it is closed.
		clearScene();
		_types = engineTypes();
		if (_game->load())
			LATTICE_LOG_INFO(Core, "The game is loaded: {} components of its own", _game->types().all().size() - _types.all().size());
		else
			LATTICE_LOG_WARN(Core, "The game is not loaded: its components do nothing until it is compiled");
		_types = _game->types();
		asset::buildScene(data, scene(), _types);
		_editor.sceneReplaced();
		_settings.forgetScene();
	}

	void EditorApp::checkGame(float deltaTime)
	{
		constexpr float kPeriod = 0.5f;
		_sinceCheck += deltaTime;
		if (!_game || !_isGameTrusted || isBuilding() || _sinceCheck < kPeriod)
			return;
		_sinceCheck = 0.0f;
		// Twice in a row: Visual Studio may still be writing it.
		if (!std::exchange(_hasGameChanged, _game->hasChanged()) || !_hasGameChanged)
			return;
		_hasGameChanged = false;
		loadGame();
	}

	void EditorApp::closeGame()
	{
		clearScene();
		_types = engineTypes();
		_game.reset();
		_project.reset();
		_isGameTrusted = false;
		_hasGameChanged = false;
	}

	void EditorApp::build(bool isPackage)
	{
		if (isBuilding())
			return;
		if (!_project || _project->game.empty() || _tools.cmake.empty())
		{
			LATTICE_LOG_WARN(Core, "There is no game to build: open a project (.lattice) that has one");
			return;
		}
		// The files of CMake are code too.
		whenTrusted([this, isPackage] {
			_isGameTrusted = true;
			std::vector<std::string> arguments{ "--build", textOf(_tools.folder), "--config", isPackage ? "Release" : _tools.configuration, "--target",
				isPackage ? _project->package() : _project->library() };
			if (!_tools.options.empty())
				arguments.push_back("--");
			arguments.insert(arguments.end(), _tools.options.begin(), _tools.options.end());
			_runner.run(std::format("{} of {}", isPackage ? "Package" : "Build", _project->name), { { _tools.cmake, std::move(arguments), _tools.folder } });
		});
	}

	void EditorApp::askRecovery(EditorSettings::Recovery kept)
	{
		const std::string name = kept.file.empty() ? "a new scene" : textOf(kept.file.filename());
		ask(std::format("The editor stopped while the code of a game was running. It had kept {}, with the changes that were not saved.", name),
			{ "Open it", "Forget it" }, [this, recovery = std::move(kept)](std::size_t answer) {
			later([this, recovery, answer] {
				if (answer == 0)
				{
					newScene();
					asset::buildScene(recovery.scene, scene(), _types);
					_sceneFile = recovery.file;
					_editor.markModified();
				}
				_settings.forgetScene();
			});
		});
	}

	// ---- Play --------------------------------------------------------------------------------

	void EditorApp::play()
	{
		if (isPlaying())
			return;
		_menu->close();
		_played = asset::captureScene(scene(), _types);
		_settings.keepScene(*_played, _sceneFile);
		_editor.beginTrial();
		_nodeCount = scene().nodeCount();
		_viewport->setPlaying(true);
		setSceneRunning(true);
	}

	void EditorApp::stop()
	{
		if (!isPlaying())
			return;
		setSceneRunning(false);
		_viewport->setPlaying(false);
		_menu->close();
		clearScene();
		asset::buildScene(*_played, scene(), _types);
		_played.reset();
		_editor.endTrial();
		_settings.forgetScene();
	}

	// ---- The scene ---------------------------------------------------------------------------

	void EditorApp::newScene()
	{
		stop();
		clearScene();
		_sceneFile.clear();
		_editor.reset();
	}

	bool EditorApp::openScene(const std::filesystem::path& file)
	{
		const std::optional<asset::SceneData> data = asset::loadSceneFile(file);
		if (!data)
			return false;	// logged

		stop();
		clearScene();
		asset::buildScene(*data, scene(), _types);
		asset::giveIds(scene());	// a file made by hand has none, or twice the same
		_sceneFile = file;
		_editor.reset();
		LATTICE_LOG_INFO(Core, "{} is open: {} nodes", textOf(file.filename()), scene().nodeCount() - 1);	// less the root
		return true;
	}

	bool EditorApp::save()
	{
		stop();		// or it would save the scene where the game left it
		if (_sceneFile.empty())
			return saveAs();
		if (!asset::saveSceneFile(_sceneFile, asset::captureScene(scene(), _types)))
			return false;	// logged
		_editor.markSaved();
		LATTICE_LOG_INFO(Core, "{} is saved", textOf(_sceneFile));
		return true;
	}

	bool EditorApp::saveAs()
	{
		stop();
		const std::optional<std::filesystem::path> file = askSceneFile(true);
		if (!file)
			return false;
		const std::filesystem::path before = std::exchange(_sceneFile, *file);
		if (save())
			return true;
		_sceneFile = before;
		return false;
	}

	std::optional<std::filesystem::path> EditorApp::askSceneFile(bool toSave)
	{
		const std::filesystem::path folder = !_sceneFile.empty() ? _sceneFile.parent_path() : _project ? _project->assets : assets().folder();
		if (toSave)
			return platform::askSaveFile(window(), "Save the scene", { "Scenes", { "lscene" } }, folder / (_sceneFile.empty() ? "Scene.lscene" : _sceneFile.filename()));
		return platform::askOpenFile(window(), "Open a scene or a project", { "Scenes and projects", { "lscene", "lattice" } }, folder);
	}

	void EditorApp::ask(std::string text, std::vector<std::string> answers, std::function<void(std::size_t)> onAnswer)
	{
		_menu->close();
		if (_dialog->isOpen())
			_questions.push_back({ std::move(text), std::move(answers), std::move(onAnswer) });
		else
			_dialog->ask(text, std::move(answers), std::move(onAnswer));
	}

	void EditorApp::whenSaved(std::function<void()> next)
	{
		stop();
		if (!_editor.isModified())
		{
			next();
			return;
		}
		const std::string name = _sceneFile.empty() ? "the new scene" : textOf(_sceneFile.filename());
		if (_dialog->isOpen())
			return;	// its answer first
		ask(std::format("Save the changes of {}?", name), { "Save", "Don't save", "Cancel" }, [this, next = std::move(next)](std::size_t answer) {
			if (answer == 0)
				later([this, next] {
					if (save())
						next();
				});
			else if (answer == 1)
				later(next);
		});
	}

	bool EditorApp::onCloseRequested()
	{
		if (!_editor.isModified() && !isPlaying())
			return true;
		later([this] { whenSaved([this] { requestQuit(); }); });
		return false;
	}

	void EditorApp::onUpdate(float deltaTime)
	{
		// One of them can ask for another: for the next frame.
		for (const std::function<void()>& action : std::exchange(_later, {}))
			action();
		if (!_questions.empty() && !_dialog->isOpen())
		{
			Question next = std::move(_questions.front());
			_questions.erase(_questions.begin());
			ask(std::move(next.text), std::move(next.answers), std::move(next.onAnswer));
		}
		_runner.update();
		checkGame(deltaTime);
		if (isPlaying() && std::exchange(_nodeCount, scene().nodeCount()) != scene().nodeCount())
		{
			asset::giveIds(scene());	// the ones that the game made have none
			_editor.sceneReplaced();
		}
		updatePanels(deltaTime);
	}

	void EditorApp::showTitle()
	{
		const std::string name = _sceneFile.empty() ? "New scene" : textOf(_sceneFile.filename());
		std::string title = std::format("{}{}{}{} - Lattice Editor", name, _editor.isModified() ? "*" : "", _project ? " - " + _project->name : "",
			isPlaying() ? " (playing)" : "");
		if (title == _title)
			return;
		_title = std::move(title);
		window().setTitle(_title);
	}

	void EditorApp::setHandles(HandleMode mode)
	{
		_viewport->handles().setMode(mode);
	}

	void EditorApp::makeToolbar(ui::Row& row)
	{
		const auto add = [&](std::string text, std::function<void()> onClick) {
			return &row.addChild<ui::Button>(font(), std::move(text), std::move(onClick), buttonStyle());
		};
		const auto addSpace = [&row] { row.addChild<ui::Row>(ui::StackSpace{ .padding = 8.0f }); };
		add("New", [this] { later([this] { whenSaved([this] { newScene(); }); }); });
		add("Open", [this] { later([this] { askOpen(); }); });
		add("Save", [this] { later([this] { save(); }); });
		addSpace();
		_undo = add("Undo", [this] { _editor.undo(); });
		_redo = add("Redo", [this] { _editor.redo(); });
		addSpace();
		_modes = { add("Move", [this] { setHandles(HandleMode::Move); }), add("Turn", [this] { setHandles(HandleMode::Turn); }), add("Scale", [this] { setHandles(HandleMode::Scale); }) };
		_axes = add("", [this] { _viewport->handles().setLocal(!_viewport->handles().isLocal()); });
		addSpace();
		_playButton = add("", [this] { later([this] { isPlaying() ? stop() : play(); }); });
		_buildButton = add("", [this] { later([this] { buildCode(); }); });
		add("Build game", [this] { later([this] { whenSaved([this] { buildGame(); }); }); });
	}

	void EditorApp::askOpen()
	{
		whenSaved([this] {
			if (const std::optional<std::filesystem::path> file = askSceneFile(false))
				open(*file);
		});
	}

	void EditorApp::onEvent(const platform::Event& event)
	{
		// A widget that has the keyboard, such as a text being typed, takes its keys first.
		const auto* const pressed = std::get_if<platform::KeyPressed>(&event);
		if (pressed == nullptr)
			return;
		using platform::Key;
		const platform::Key key = pressed->key;
		if (_dialog->isOpen())
		{
			if (key == Key::Enter)
				_dialog->answer(0);
			else if (key == Key::Escape)
				_dialog->answer(_dialog->answers().size() - 1);
			return;	// the question first
		}
		if (key == Key::F5 || (key == Key::Escape && isPlaying() && !_menu->isOpen()))
		{
			later([this] { isPlaying() ? stop() : play(); });
			return;
		}
		if (isPlaying() && key != Key::Escape)
			return;	// the other ones are for the game

		const bool isAlt = input().isKeyDown(Key::LeftAlt) || input().isKeyDown(Key::RightAlt);
		const ui::Modifiers modifiers{ .control = !isAlt && (input().isKeyDown(Key::LeftControl) || input().isKeyDown(Key::RightControl)),
			.shift = input().isKeyDown(Key::LeftShift) || input().isKeyDown(Key::RightShift) };
		if (_viewport->isPressed())
			return;	// the keys fly, or the mouse drags a handle
		if (key == Key::Escape)
			_menu->close();
		else if (ui::isShortcut(key, modifiers, "Z"))
			modifiers.shift ? _editor.redo() : _editor.undo();
		else if (ui::isShortcut(key, modifiers, "Y"))
			_editor.redo();
		else if (ui::isShortcut(key, modifiers, "D"))
			_editor.duplicate(_editor.selected());
		else if (ui::isShortcut(key, modifiers, "S"))
			later([this, isElsewhere = modifiers.shift] { isElsewhere ? saveAs() : save(); });
		else if (ui::isShortcut(key, modifiers, "O"))
			later([this] { askOpen(); });
		else if (ui::isShortcut(key, modifiers, "N"))
			later([this] { whenSaved([this] { newScene(); }); });
		else if (modifiers.control || isAlt)
			return;
		else if (key == Key::Delete)
			_editor.remove(_editor.selected());
		else if (key == Key::W)
			setHandles(HandleMode::Move);
		else if (key == Key::E)
			setHandles(HandleMode::Turn);
		else if (key == Key::R)
			setHandles(HandleMode::Scale);
		else if (key == Key::F)
			_viewport->showSelected();
	}

	void EditorApp::updatePanels(float deltaTime)
	{
		_hierarchy->update();
		_inspector->update();
		_material->update();
		_files->update(deltaTime);
		const std::size_t pages = renderer().shadowSettings().poolSize / 128;	// along a side
		_performance->update(deltaTime, renderer().stats(), pages * pages);
		_undo->setText(_editor.canUndo() ? std::format("Undo {}", _editor.undoName()) : "Undo");
		_redo->setText(_editor.canRedo() ? std::format("Redo {}", _editor.redoName()) : "Redo");
		for (std::size_t i = 0; i < _modes.size(); ++i)
			_modes[i]->setOn(static_cast<std::size_t>(_viewport->handles().mode()) == i);
		_axes->setText(_viewport->handles().isLocal() ? "Axes: node" : "Axes: world");
		_playButton->setText(isPlaying() ? "Stop" : "Play");
		_playButton->setOn(isPlaying());
		_buildButton->setText(isBuilding() ? "Building..." : "Build code");
		_buildButton->setOn(isBuilding());
		showTitle();
	}

	void EditorApp::onRenderScene(const renderer::RenderTargets& window)
	{
		_viewport->fly(input(), time().deltaTime);
		_viewport->render(commandList(), time().fixedAlpha, time().deltaTime);
		_material->preview().render(commandList(), time().deltaTime);
		// The panels cover it, but not before their first place, nor while the window grows.
		commandList().clearRenderTarget(window.color, window.clearColor);
	}
}
