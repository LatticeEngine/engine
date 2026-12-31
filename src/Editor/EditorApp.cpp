#include "EditorApp.h"

#include <format>
#include <optional>
#include <utility>

#include "Asset/SceneConversion.h"
#include "Asset/SceneFile.h"
#include "Logging/LogHistory.h"
#include "Logging/Logger.h"
#include "Math/Color.h"
#include "Renderer/RegisterComponents.h"
#include "Scene/ComponentTypes.h"
#include "Scene/Scene.h"
#include "UI/LogView.h"
#include "UI/Panel.h"
#include "UI/Splitter.h"
#include "UI/Stack.h"
#include "UI/Text.h"
#include "Viewport.h"

namespace lattice::editor {
	namespace {
		// A grey picked on the screen, a little blue.
		math::Vec4 grey(float value)
		{
			return math::srgbToLinear(math::Vec4(value, value * 1.08f, value * 1.22f, 1.0f));
		}

		std::string nameOf(const std::filesystem::path& file)
		{
			const std::u8string name = file.filename().u8string();
			return std::string(name.begin(), name.end());
		}
	}

	EditorApp::EditorApp(const engine::ApplicationDesc& desc, std::filesystem::path sceneFile, std::shared_ptr<const logging::LogHistory> history)
		: Application(desc), _sceneFile(std::move(sceneFile)), _history(std::move(history))
	{
		setSceneRunning(false);	// Play comes at step 14
	}

	void EditorApp::onStartup()
	{
		makePanels();
		openScene();
	}

	void EditorApp::makePanels()
	{
		using ui::Direction;
		using ui::Side;
		using ui::Splitter;

		auto& rows = widgets().addChild<Splitter>(Direction::Down, Side::Second, 240.0f);
		auto& columns = rows.addChild<Splitter>(Direction::Right, Side::First, 240.0f);
		const ui::TextStyle hint{ .size = 13.0f, .color = { 1.0f, 1.0f, 1.0f, 0.15f } };
		addPanel(columns, "Hierarchy").addChild<ui::Column>(ui::StackSpace{ .padding = 8.0f }).addChild<ui::Text>(font(), "Empty for now", hint);
		auto& middle = columns.addChild<Splitter>(Direction::Right, Side::Second, 300.0f);
		_viewport = &middle.addChild<Viewport>(device(), swapChain().format(), _camera);
		addPanel(middle, "Inspector").addChild<ui::Column>(ui::StackSpace{ .padding = 8.0f }).addChild<ui::Text>(font(), "Empty for now", hint);
		_console = &addPanel(rows, "Console").addChild<ui::LogView>(font(), _history);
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

	void EditorApp::openScene()
	{
		const std::optional<asset::SceneData> data = asset::loadSceneFile(_sceneFile);
		if (!data)
			return;	// logged

		// Those of a game are not loaded yet (step 13): their components are kept as they are in the file, and do nothing.
		scene::ComponentTypes types;
		scene::registerComponents(types);
		renderer::registerComponents(types);
		asset::buildScene(*data, scene(), types);

		const std::string name = nameOf(_sceneFile);
		window().setTitle(std::format("{} - Lattice Editor", name));
		LATTICE_LOG_INFO(Core, "{} is open: {} nodes", name, scene().nodeCount() - 1);	// less the root
	}

	void EditorApp::onRenderScene(const renderer::RenderTargets& window)
	{
		_viewport->fly(input(), time().deltaTime);
		_viewport->render(commandList(), renderer(), time().deltaTime);
		// The panels cover it, but not before their first place, nor while the window grows.
		commandList().clearRenderTarget(window.color, window.clearColor);
	}
}
